// Native NBT EVO RA plugin. Models are touched only on the HMI dispatcher.
// Network diagnostics run in the separate collector process, never in HmiMain3D.
#include "plugin_factory.h"
#include "gauge_core.h"
#include "dial_scales.h"
#include "diagnostic_worker.h"
#include "diagnostic_gateway.h"
#include "boost_preferences.h"
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <sys/wait.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#if defined(__arm__)
// C++98 target ABI gates. Host builds have 64-bit pointers and cannot prove these.
typedef char bd_pointer_size[(sizeof(void*)==4) ? 1 : -1];
typedef char bd_parcel_size[(sizeof(bmw::Parcel)==20) ? 1 : -1];
typedef char bd_message_size[(sizeof(bmw::Message)==80 && __alignof__(bmw::Message)==8) ? 1 : -1];
typedef char bd_std_string_size[(sizeof(std::string)==4) ? 1 : -1];
typedef char bd_delegate_size[(sizeof(bmw::Delegate<bool,const bmw::Parcel&>)==8) ? 1 : -1];
#endif

namespace {
/* Runs a function on the HMI dispatcher thread on a repeat, per the Runnable contract
   in the SDK header: the framework never frees it, so a finite task deletes itself and
   an endless one reposts and returns.  times == 0 means forever. */
class RepeatingTask : public bmw::Runnable {
public:
    RepeatingTask(void (*fn)(void*), void* arg, bmw::PluginApp* app,
                  unsigned every_ms, unsigned times)
        : fn_(fn), arg_(arg), app_(app), every_(every_ms), left_(times) {}
    virtual void run() {
        fn_(arg_);
        if (left_ == 0u || --left_) app_->post(this, every_);
        else delete this;
    }
private:
    void (*fn_)(void*);
    void* arg_;
    bmw::PluginApp* app_;
    unsigned every_;
    unsigned left_;
};

// In the installed AppFramework, this message reads a UInt32 key from its
// Parcel and dispatches through the primary invokeDataUpdate virtual.
const unsigned kDataUpdateMessage = 0x40000003u;
const unsigned kPollKey = 0x4244504cu; // BDPL, private to this app
const unsigned kActivePollIntervalMs = 25u;
const unsigned kIdlePollIntervalMs = 250u;
const char kCollector[] = "/var/opt/hmi/data/ID5/Plugins/BoostDeck/boostdeck-collector-qnx";
const char kPreferences[] = "/var/opt/hmi/data/ID5/BoostDeck.prefs";
const unsigned kBarCount = 9;
const unsigned kVerticalSlot = 8;
const char* const kGaugeCaptions[][2] = {
#define SIGNAL(id, name, lo, hi, unit, wide, narrow) {wide, narrow},
#include "boost_signals.def"
#undef SIGNAL
};
const unsigned kVerticalFirst = 56100;
const unsigned kVerticalSteps = 20;
/* One caption image per signal, in the two tile shapes: the wide tiles index
   kCaptionFirst, the vertical gauge kCaptionVerticalFirst.  tools/make_captions.py
   renders them from boost_signals.def, so the two stay in step.  This is kept in
   preference to upstream's kGaugeCaptions text variants: the HMI gives a text model a
   fixed font, so shortening the words cannot shrink them, and a smaller caption was the
   point.  The wide/narrow strings stay in the .def for the plugins that do use them. */
const unsigned kCaptionFirst = 56400;
const unsigned kCaptionVerticalFirst = 56500;
const unsigned kTransparent = 57000;
const unsigned kDialFirst = 57001;
const unsigned kCircularSteps = 12;
const unsigned kAlertSignals[] = {BD_COOLANT, BD_OIL_TEMP, BD_OIL};
const char* const kSettingLabels[] = {
    "Pressure", "Speed", "Temperature", "Gauge style", "Alert mode",
    "Coolant high", "Oil temp high", "Oil pressure low"
};

void settingValue(const BoostPreferences& prefs, unsigned row, unsigned choice, char* text, size_t size) {
    static const char* const values[][3]={
        {"psi","bar","kPa"}, {"mph","km/h",0}, {"\260F","\260C",0},
        {"Bars","Circular dials",0}, {"Screen + soft chime","Screen only",0},
    };
    if (row<BOOST_COOLANT_ALERT) snprintf(text,size,"%s",values[row][choice]);
    else if (!choice) snprintf(text,size,"Off");
    else {
        const unsigned alarm=row-BOOST_COOLANT_ALERT, signal=kAlertSignals[alarm];
        const unsigned units=prefs.units(signal);
        const double value=bd_display_selected(signal,boostAlertThreshold(alarm,choice),units);
        const int decimals=units==1 ? (alarm==2 ? 2 : 1) : 0;
        snprintf(text,size,"%.*f %s",decimals,value,bd_unit_selected(signal,units));
    }
}
const char kAssignments[] = "/var/opt/hmi/data/ID5/BoostDeck.signals";
/* A short record of what CDS delivered, for confirming the fallback works on the car.
   Hard-capped: writing from a framework callback is what starved the DSI link during
   the MOST registry work, and the poll below runs for as long as the plugin does. */
const char kCdsLog[] = "/var/opt/hmi/data/ID5/Plugins/BoostDeck/cds.txt";
const unsigned kCdsLogMaxLines = 400;
/* CDS pushes only on change, so a steady engine can go minutes without an update and a
   last-seen timestamp alone cannot distinguish steady from dead.  Re-reading on a clock
   keeps the timestamp meaningful; one async call every two seconds is nothing next to
   the 266 synchronous availability calls that tripped the watchdog. */
const unsigned kCdsPollMs = 2000;
const uint64_t kCdsStaleMs = 10000;
/* Oil reported 0 and -48 on the car while coolant stayed plausible and kept cooling.
   -48 is an invalid-signal sentinel; 0 arrives with it.  A gauge must not show either,
   and no reading at or below freezing is worth displaying from this source. */
const double kCdsMinTemp = 0.5;
/* One read of the car's own CDS registry, plus a short list of candidate tyre keys.
   The 266 names tested earlier came from one open-source library, and this car was only
   ever asked about those -- anything BMW serves under a name that library never learned
   went untested, which is exactly where tyre pressure would hide.  Sliced a few per tick
   and bounded: a single synchronous pass over a long list is what the watchdog killed. */
const char* const kCdsCandidates[] = {
    "cds.apiRegistry", "sensors.tirePressureWarning", "sensors.tirePressure",
    "sensors.tirePressures", "sensors.tirePressureValue", "sensors.tirePressureValues",
    "sensors.tirePressureStatus", "sensors.tirePressureData", "sensors.tirePressureInfo",
    "sensors.tirePressureDisplay", "sensors.tirePressureCurrent", "sensors.tirePressureActual",
    "sensors.tirePressureTarget", "sensors.tirePressureSetpoint",
    "sensors.tirePressureRecommended", "sensors.tirePressureLoss",
    "sensors.tirePressureMonitoring", "sensors.tirePressureDetail",
    "sensors.tirePressureDetails", "sensors.tirePressurePerWheel", "sensors.tirePressureAll",
    "sensors.tirePressureSystem", "sensors.tireTemperature", "sensors.tireTemperatures",
    "sensors.tireTemp", "sensors.tireStatus", "sensors.tireState", "sensors.tireInfo",
    "sensors.tireData", "sensors.tireDetails", "sensors.tires", "sensors.tire",
    "sensors.tyrePressure", "sensors.tyrePressures", "sensors.tyrePressureStatus",
    "sensors.tyreTemperature", "sensors.tyreStatus", "sensors.tyres", "sensors.wheelPressure",
    "sensors.wheelPressures", "sensors.wheelStatus", "sensors.wheelData", "sensors.wheelInfo",
    "sensors.wheels", "sensors.wheel", "sensors.rdc", "sensors.rdcStatus", "sensors.rdcData",
    "sensors.rdcInfo", "sensors.rdcPressure", "sensors.tpms", "sensors.tpmsStatus",
    "sensors.tpmsData", "sensors.pressure", "sensors.pressures", "vehicle.tirePressure",
    "vehicle.tirePressures", "vehicle.tirePressureValue", "vehicle.tirePressureValues",
    "vehicle.tirePressureStatus", "vehicle.tirePressureData", "vehicle.tirePressureInfo",
    "vehicle.tirePressureDisplay", "vehicle.tirePressureCurrent", "vehicle.tirePressureActual",
    "vehicle.tirePressureTarget", "vehicle.tirePressureSetpoint",
    "vehicle.tirePressureRecommended", "vehicle.tirePressureLoss",
    "vehicle.tirePressureMonitoring", "vehicle.tirePressureDetail",
    "vehicle.tirePressureDetails", "vehicle.tirePressurePerWheel", "vehicle.tirePressureAll",
    "vehicle.tirePressureSystem", "vehicle.tireTemperature", "vehicle.tireTemperatures",
    "vehicle.tireTemp", "vehicle.tireStatus", "vehicle.tireState", "vehicle.tireInfo",
    "vehicle.tireData", "vehicle.tireDetails", "vehicle.tires", "vehicle.tire",
    "vehicle.tyrePressure", "vehicle.tyrePressures", "vehicle.tyrePressureStatus",
    "vehicle.tyreTemperature", "vehicle.tyreStatus", "vehicle.tyres", "vehicle.wheelPressure",
    "vehicle.wheelPressures", "vehicle.wheelStatus", "vehicle.wheelData", "vehicle.wheelInfo",
    "vehicle.wheels", "vehicle.wheel", "vehicle.rdc", "vehicle.rdcStatus", "vehicle.rdcData",
    "vehicle.rdcInfo", "vehicle.rdcPressure", "vehicle.tpms", "vehicle.tpmsStatus",
    "vehicle.tpmsData", "vehicle.pressure", "vehicle.pressures", "driving.tirePressure",
    "driving.tirePressures", "driving.tirePressureValue", "driving.tirePressureValues",
    "driving.tirePressureStatus", "driving.tirePressureData", "driving.tirePressureInfo",
    "driving.tirePressureDisplay", "driving.tirePressureCurrent", "driving.tirePressureActual",
    "driving.tirePressureTarget", "driving.tirePressureSetpoint",
    "driving.tirePressureRecommended", "driving.tirePressureLoss",
    "driving.tirePressureMonitoring", "driving.tirePressureDetail",
    "driving.tirePressureDetails", "driving.tirePressurePerWheel", "driving.tirePressureAll",
    "driving.tirePressureSystem", "driving.tireTemperature", "driving.tireTemperatures",
    "driving.tireTemp", "driving.tireStatus", "driving.tireState", "driving.tireInfo",
    "driving.tireData", "driving.tireDetails", "driving.tires", "driving.tire",
    "driving.tyrePressure", "driving.tyrePressures", "driving.tyrePressureStatus",
    "driving.tyreTemperature", "driving.tyreStatus", "driving.tyres", "driving.wheelPressure",
    "driving.wheelPressures", "driving.wheelStatus", "driving.wheelData", "driving.wheelInfo",
    "driving.wheels", "driving.wheel", "driving.rdc", "driving.rdcStatus", "driving.rdcData",
    "driving.rdcInfo", "driving.rdcPressure", "driving.tpms", "driving.tpmsStatus",
    "driving.tpmsData", "driving.pressure", "driving.pressures", "car.tirePressure",
    "car.tirePressures", "car.tirePressureValue", "car.tirePressureValues",
    "car.tirePressureStatus", "car.tirePressureData", "car.tirePressureInfo",
    "car.tirePressureDisplay", "car.tirePressureCurrent", "car.tirePressureActual",
    "car.tirePressureTarget", "car.tirePressureSetpoint", "car.tirePressureRecommended",
    "car.tirePressureLoss", "car.tirePressureMonitoring", "car.tirePressureDetail",
    "car.tirePressureDetails", "car.tirePressurePerWheel", "car.tirePressureAll",
    "car.tirePressureSystem", "car.tireTemperature", "car.tireTemperatures", "car.tireTemp",
    "car.tireStatus", "car.tireState", "car.tireInfo", "car.tireData", "car.tireDetails",
    "car.tires", "car.tire", "car.tyrePressure", "car.tyrePressures", "car.tyrePressureStatus",
    "car.tyreTemperature", "car.tyreStatus", "car.tyres", "car.wheelPressure",
    "car.wheelPressures", "car.wheelStatus", "car.wheelData", "car.wheelInfo", "car.wheels",
    "car.wheel", "car.rdc", "car.rdcStatus", "car.rdcData", "car.rdcInfo", "car.rdcPressure",
    "car.tpms", "car.tpmsStatus", "car.tpmsData", "car.pressure", "car.pressures",
    "chassis.tirePressure", "chassis.tirePressures", "chassis.tirePressureValue",
    "chassis.tirePressureValues", "chassis.tirePressureStatus", "chassis.tirePressureData",
    "chassis.tirePressureInfo", "chassis.tirePressureDisplay", "chassis.tirePressureCurrent",
    "chassis.tirePressureActual", "chassis.tirePressureTarget", "chassis.tirePressureSetpoint",
    "chassis.tirePressureRecommended", "chassis.tirePressureLoss",
    "chassis.tirePressureMonitoring", "chassis.tirePressureDetail",
    "chassis.tirePressureDetails", "chassis.tirePressurePerWheel", "chassis.tirePressureAll",
    "chassis.tirePressureSystem", "chassis.tireTemperature", "chassis.tireTemperatures",
    "chassis.tireTemp", "chassis.tireStatus", "chassis.tireState", "chassis.tireInfo",
    "chassis.tireData", "chassis.tireDetails", "chassis.tires", "chassis.tire",
    "chassis.tyrePressure", "chassis.tyrePressures", "chassis.tyrePressureStatus",
    "chassis.tyreTemperature", "chassis.tyreStatus", "chassis.tyres", "chassis.wheelPressure",
    "chassis.wheelPressures", "chassis.wheelStatus", "chassis.wheelData", "chassis.wheelInfo",
    "chassis.wheels", "chassis.wheel", "chassis.rdc", "chassis.rdcStatus", "chassis.rdcData",
    "chassis.rdcInfo", "chassis.rdcPressure", "chassis.tpms", "chassis.tpmsStatus",
    "chassis.tpmsData", "chassis.pressure", "chassis.pressures"
};
const unsigned kCdsCandidateCount = sizeof kCdsCandidates / sizeof kCdsCandidates[0];

}

class BoostDeck : public bmw::PluginApp {
    int fd_;
    unsigned poll_generation_;
    bd_frame frame_;
    uint64_t received_;
    pid_t collector_;
    bool stopping_;
    bool gauges_visible_;
    BoostPreferences preferences_;
    BoostAlerts alerts_;
    pid_t tone_;
    uint64_t last_tone_;
    unsigned alert_mask_;
    uint64_t retry_at_;
    unsigned char signals_[2][kBarCount];
    bool diesel_;
    unsigned editing_;
    void loadAssignments();
    void updateAssignments();
    bool saveAssignments();
    void assignmentsChanged();
    void startVisibleCollector();
    void updateSettings();
    void updateAlerts(uint64_t now, uint64_t elapsed);
    void stopTone();
    void reapTone();
    void restartCollector();
    char labels_[kBarCount][128];
    unsigned images_[kBarCount], dials_[kBarCount];
    void postPoll();
    /* Last good Car Data Service temperatures, in Celsius as CDS reports them, which is
       also what the collector puts in frame_ -- so either source feeds the same path. */
    double cds_oil_, cds_coolant_;
    uint64_t cds_oil_ms_, cds_coolant_ms_;
    unsigned cds_lines_;
    unsigned cds_probe_i_;
    char cds_last_[256];
    bool cdsTemperature(unsigned signal, double* out) const;
    void cdsProbeStep();
    static void cdsProbeEntry(void* self);
    void cdsStart();
    void cdsRead(const char* name);
    void cdsAppend(const char* line);
    bool onCdsValue(const bmw::BasicString<unsigned short>& value);
    static void cdsStartEntry(void* self);
    static void cdsReadEntry(void* self);
public:
    BoostDeck(bmw::IDispatcher& d, bmw::BasicString<char> name, unsigned maj, unsigned mn,
              bmw::RHMIInterfaceVersion rhmi, const bmw::Bundle& cfg, const bmw::Bundle& res)
        : bmw::PluginApp(d,name,maj,mn,rhmi,cfg,res), fd_(-1), poll_generation_(0),
          received_(0), collector_(-1), stopping_(false), gauges_visible_(false),
          tone_(-1), last_tone_(0), alert_mask_(0),
          retry_at_(0), diesel_(false), editing_(kBarCount),
          cds_oil_(0), cds_coolant_(0), cds_oil_ms_(0), cds_coolant_ms_(0),
          cds_lines_(0), cds_probe_i_(0) {
        cds_last_[0] = 0;
        resetDisplay();
    }
    virtual ~BoostDeck() { shutdown(); }
    virtual bool onInit();
    virtual bool onFinalize() { shutdown(); return true; }
    virtual bool invokeDataUpdate(unsigned key, const bmw::Parcel& data);
    /* Slot 30.  The framework delivers CDS updates here and its own implementation
       routes them on to the registered handlers, so this records the value and chains;
       swallowing it would stop the delegate firing. */
    virtual bool invokeCDSUpdate(bmw::BasicString<char>& property,
                                 bmw::BasicString<unsigned short>& value);
    bool gaugeVisibility(const bmw::Parcel&);
    template <unsigned Color> bool changeColor(const bmw::Parcel&) {
        BoostPreferences changed=preferences_;
        changed.color=Color;
        if (changed.save(kPreferences)) {
            preferences_=changed;
            updateModel(118u,bmw::BasicString<char>(""));
        } else updateModel(118u,bmw::BasicString<char>("Could not save settings"));
        updateSettings();
        refresh();
        return true;
    }
    template <unsigned Row, unsigned Choice> bool changeSetting(const bmw::Parcel&) {
        if (preferences_.choice[Row]==Choice) return true;
        BoostPreferences changed=preferences_;
        changed.choice[Row]=Choice;
        if (!changed.save(kPreferences)) {
            updateModel(118u,bmw::BasicString<char>("Could not save settings"));
            return true;
        }
        preferences_=changed;
        if (Row>=BOOST_COOLANT_ALERT) {
            alerts_.reset(Row-BOOST_COOLANT_ALERT);
            restartCollector();
        }
        updateModel(118u,bmw::BasicString<char>(""));
        updateSettings();
        refresh();
        return true;
    }
    template <unsigned Slot> bool editGauge(const bmw::Parcel& event) {
        bool show;
        if (event.readBool(show)) {
            if (show) {
                editing_=Slot;
                for (unsigned signal=0;signal<BD_COUNT;++signal)
                    updateModel(5300u+signal,signals_[diesel_][Slot]==signal);
            }
            else if (editing_==Slot) editing_=kBarCount;
        }
        return true;
    }
    template <unsigned Signal> bool changeGauge(const bmw::Parcel&) {
        if (editing_<kBarCount && signals_[diesel_][editing_]!=Signal) {
            unsigned char& selected=signals_[diesel_][editing_];
            const unsigned char before=selected;
            selected=Signal;
            if (saveAssignments()) assignmentsChanged();
            else {
                selected=before;
                updateModel(340u+editing_,bmw::BasicString<char>("Could not save gauge selection"));
            }
        }
        return true;
    }
    template <bool Diesel> bool changeProfile(const bmw::Parcel&) {
        if (diesel_!=Diesel) {
            diesel_=Diesel;
            if (saveAssignments()) assignmentsChanged();
            else {
                diesel_=!Diesel;
                updateModel(360u,bmw::BasicString<char>("Could not save engine profile"));
            }
        }
        return true;
    }
    void reapCollector() {
        if (collector_ <= 0) return;
        pid_t ended = waitpid(collector_, 0, WNOHANG);
        if (ended == collector_ || (ended < 0 && errno == ECHILD)) {
            collector_ = -1;
            stopping_ = false;
        }
    }
    void stopCollector() {
        reapCollector();
        if (collector_ > 0 && !stopping_) {
            kill(collector_, SIGTERM);
            stopping_ = true;
        }
    }
    void shutdown() {
        gauges_visible_=false;
        stopCollector();
        stopTone();
        if (fd_>=0) { close(fd_); fd_=-1; }
    }
    void resetDisplay() {
        memset(&frame_,0,sizeof frame_); memset(labels_,0,sizeof labels_);
        memset(images_,0,sizeof images_);
        memset(dials_,0,sizeof dials_);
        received_=0;
    }
    void refresh();
    void poll();
};

bool BoostDeck::onInit() {
    shutdown();
    resetDisplay();
    loadAssignments();
    struct sockaddr_in a;
    fd_=socket(AF_INET,SOCK_DGRAM,0);
    memset(&a,0,sizeof a); a.sin_family=AF_INET; a.sin_port=htons(BD_UDP_PORT);
    a.sin_addr.s_addr=htonl(INADDR_LOOPBACK);
    if (fd_>=0 && (fcntl(fd_,F_SETFL,O_NONBLOCK)<0 || fcntl(fd_,F_SETFD,FD_CLOEXEC)<0 ||
        bind(fd_,reinterpret_cast<struct sockaddr*>(&a),sizeof a)<0)) {
        close(fd_); fd_=-1;
    }
    bmw::Delegate<bool,const bmw::Parcel&> action;
    action.m_obj=this;
    // BMW sends event 11 with a bool when this HMI state becomes visible or hidden.
    action.m_exec=&bmw::Delegate<bool,const bmw::Parcel&>::execImpl<BoostDeck,&BoostDeck::gaugeVisibility>;
    addHandler(100u,11u,action);
    typedef bmw::Delegate<bool,const bmw::Parcel&> Action;
    typedef bool (*Handler)(void*,const bmw::Parcel&);
    static const Handler colorHandlers[] = {
        &Action::execImpl<BoostDeck,&BoostDeck::changeColor<0> >,
        &Action::execImpl<BoostDeck,&BoostDeck::changeColor<1> >,
        &Action::execImpl<BoostDeck,&BoostDeck::changeColor<2> >,
        &Action::execImpl<BoostDeck,&BoostDeck::changeColor<3> >,
        &Action::execImpl<BoostDeck,&BoostDeck::changeColor<4> >,
        &Action::execImpl<BoostDeck,&BoostDeck::changeColor<5> >,
        &Action::execImpl<BoostDeck,&BoostDeck::changeColor<6> >,
        &Action::execImpl<BoostDeck,&BoostDeck::changeColor<7> >,
        &Action::execImpl<BoostDeck,&BoostDeck::changeColor<kMulticolor> >
    };
    typedef char color_handler_count[(sizeof colorHandlers/sizeof colorHandlers[0] ==
                                      sizeof kColorNames/sizeof kColorNames[0]) ? 1 : -1];
    (void)sizeof(color_handler_count);
    for (unsigned i=0;i<sizeof colorHandlers/sizeof colorHandlers[0];++i) {
        action.m_exec=colorHandlers[i];
        addHandler(40u+i,action);
    }
    static const Handler settingHandlers[][10]={
#define C(row, choice) &Action::execImpl<BoostDeck,&BoostDeck::changeSetting<row, choice> >
#define TWO(row) C(row, 0), C(row, 1)
#define SIX(row) TWO(row), C(row, 2), C(row, 3), C(row, 4), C(row, 5)
#define TEN(row) SIX(row), C(row, 6), C(row, 7), C(row, 8), C(row, 9)
        {TWO(BOOST_PRESSURE), C(BOOST_PRESSURE, 2)}, {TWO(BOOST_SPEED)},
        {TWO(BOOST_TEMPERATURE)}, {TWO(BOOST_STYLE)}, {TWO(BOOST_CHIME)},
        {TEN(BOOST_COOLANT_ALERT)}, {TEN(BOOST_OIL_TEMP_ALERT)},
        {SIX(BOOST_OIL_PRESSURE_ALERT)}
#undef TEN
#undef SIX
#undef TWO
#undef C
    };
    for (unsigned row=0;row<BOOST_SETTING_COUNT;++row) {
        for (unsigned choice=0;choice<kBoostChoices[row];++choice) {
            action.m_exec=settingHandlers[row][choice];
            addHandler(2400u+20u*row+choice,action);
        }
    }
    action.m_exec=&Action::execImpl<BoostDeck,&BoostDeck::changeProfile<false> >;
    addHandler(502u,action);
    action.m_exec=&Action::execImpl<BoostDeck,&BoostDeck::changeProfile<true> >;
    addHandler(503u,action);
    static const Handler editors[] = {
#define EDIT(slot) &Action::execImpl<BoostDeck,&BoostDeck::editGauge<slot> >
        EDIT(0), EDIT(1), EDIT(2), EDIT(3), EDIT(4), EDIT(5),
        EDIT(6), EDIT(7), EDIT(8)
#undef EDIT
    };
    for (unsigned i=0;i<kBarCount;++i) {
        action.m_exec=editors[i];
        addHandler(510u+i,11u,action);
    }
    static const Handler changes[] = {
#define SIGNAL(id, name, lo, hi, unit, wide, narrow) &Action::execImpl<BoostDeck,&BoostDeck::changeGauge<BD_##id> >,
#include "boost_signals.def"
#undef SIGNAL
    };
    for (unsigned i=0;i<BD_COUNT;++i) {
        action.m_exec=changes[i];
        addHandler(600u+i,action);
    }
    preferences_.load(kPreferences, sizeof kColorNames / sizeof kColorNames[0]);
    updateSettings();
    updateAssignments();
    if (fd_>=0) {
        ++poll_generation_;
        postPoll();
    }
    /* Off the init path: onInit is on the HMI startup sequence and the framework's CDS
       connection may not be up this early. */
    post(new RepeatingTask(&BoostDeck::cdsStartEntry, this, this, 5000u, 1u), 5000u);
    return true;
}

bool BoostDeck::gaugeVisibility(const bmw::Parcel& event) {
    bool visible;
    if (!event.readBool(visible) || gauges_visible_==visible) return true;
    gauges_visible_=visible;
    if (visible) {
        retry_at_=0;
        startVisibleCollector();
    } else {
        stopCollector();
        stopTone();
        received_=0;
        memset(&frame_,0,sizeof frame_);
        refresh();
    }
    return true;
}

void BoostDeck::startVisibleCollector() {
    if (!gauges_visible_ || collector_>0 || fd_<0 ||
        bd_mono_ms()<retry_at_) return;
    const DiagnosticGateway gateway("/var/opt/hmi/data/ID5/Plugins/" "BoostDeck" "/gateway-ip.txt");
    const DiagnosticTransport transport("/var/opt/hmi/data/ID5/Plugins/" "BoostDeck" "/transport.txt");
    unsigned mask=0;
    for (unsigned i=0;i<kBarCount;++i) mask |= 1u << signals_[diesel_][i];
    for (unsigned i=0;i<3;++i)
        if (preferences_.choice[BOOST_COOLANT_ALERT+i]) mask |= 1u<<kAlertSignals[i];
    if (preferences_.choice[BOOST_OIL_PRESSURE_ALERT]) mask |= 1u<<BD_RPM;
    char selected[16];
    snprintf(selected,sizeof selected,"%u",mask);
    const char *args[]={kCollector,"--host",gateway.host(),"--transport",transport.mode(),
                       "--session","--signals",selected,
                       0,0,0};
    /* First free slot, found rather than counted. A fixed 6 was correct until --transport
       added two arguments above, after which --ethanol overwrote --signals and left its
       value as a stray argument: the collector printed usage and exited, so the gauges had
       no source at all. Deriving it cannot drift if an argument is inserted again. */
    unsigned next=0;
    while (next < sizeof args / sizeof args[0] && args[next]) ++next;
    if (mask & (1u<<BD_ETHANOL)) args[next++]="--ethanol";
    if (diesel_) args[next]="--diesel";
    collector_=launch(args,-1);
    retry_at_=bd_mono_ms()+2000;
}

void BoostDeck::updateSettings() {
    char label[80];
    snprintf(label,sizeof label,"Gauge color: %s",kColorNames[preferences_.color]);
    updateModel(110u,bmw::BasicString<char>(label));
    for (unsigned color=0;color<sizeof kColorNames / sizeof kColorNames[0];++color)
        updateModel(5200u+color,preferences_.color==color);
    for (unsigned row=0;row<BOOST_SETTING_COUNT;++row) {
        char value[32];
        settingValue(preferences_,row,preferences_.choice[row],value,sizeof value);
        snprintf(label,sizeof label,"%s: %s",kSettingLabels[row],value);
        updateModel(120u+row,bmw::BasicString<char>(label));
        for (unsigned choice=0;choice<kBoostChoices[row];++choice) {
            settingValue(preferences_,row,choice,value,sizeof value);
            updateModel(700u+row*20u+choice,bmw::BasicString<char>(value));
            updateModel(5000u+row*20u+choice,preferences_.choice[row]==choice);
        }
    }
}

void BoostDeck::reapTone() {
    if (tone_>0) {
        pid_t ended=waitpid(tone_,0,WNOHANG);
        if (ended==tone_ || (ended<0 && errno==ECHILD)) tone_=-1;
    }
}

void BoostDeck::stopTone() {
    reapTone();
    if (tone_>0) kill(tone_,SIGTERM);
}

void BoostDeck::updateAlerts(uint64_t now, uint64_t elapsed) {
    unsigned mask=0;
    bool chime=false;
    for (unsigned i=0;i<3;++i) {
        const unsigned option=preferences_.choice[BOOST_COOLANT_ALERT+i];
        const unsigned signal=kAlertSignals[i];
        if (i==2 && received_ && bd_is_fresh(&frame_,BD_RPM,elapsed) && frame_.value[BD_RPM]<600)
            alerts_.reset(i);
        const bool valid=received_ && bd_is_fresh(&frame_,signal,elapsed) &&
            (i!=2 || (bd_is_fresh(&frame_,BD_RPM,elapsed) && frame_.value[BD_RPM]>=600));
        bool entered=false;
        const uint64_t sample=valid && received_>frame_.age_ms[signal] ?
            received_-frame_.age_ms[signal] : 0;
        if (alerts_.evaluate(i,option!=0,sample!=0,frame_.value[signal],
                             option ? boostAlertThreshold(i,option) : 0,sample,entered))
            mask|=1u<<i;
        chime=chime || entered;
    }
    if (mask!=alert_mask_) {
        static const char* const text[]={"Coolant hot", "Oil temp high", "Oil pressure low"};
        static const unsigned priority[]={2,0,1};
        char banner[96]="";
        for (unsigned i=0;i<3;++i) {
            if (!(mask&(1u<<priority[i]))) continue;
            if (*banner) strcat(banner," | ");
            strcat(banner,text[priority[i]]);
        }
        updateModel(119u,bmw::BasicString<char>(banner));
        updateModel(68u,bmw::ImageID(mask ? 56999u : kTransparent));
        alert_mask_=mask;
    }
    if (chime && !preferences_.choice[BOOST_CHIME] && tone_<0 &&
        (!last_tone_ || now-last_tone_>=12000)) {
        const char* args[]={kCollector,"--alert-tone",0};
        tone_=launch(args,-1);
        last_tone_=now;
    }
}

void BoostDeck::postPoll() {
    // The framework copies the Message and Parcel into its own queue. Entries
    // carry only data, so clearing the queue needs no code from this module.
    bmw::Parcel data;
    data.writeUInt32(kPollKey);
    data.writeUInt32(poll_generation_);
    bmw::Message message(kDataUpdateMessage, data);
    post(message, collector_ > 0 ? kActivePollIntervalMs : kIdlePollIntervalMs);
}

bool BoostDeck::invokeDataUpdate(unsigned key, const bmw::Parcel& data) {
    if (key!=kPollKey) return bmw::PluginApp::invokeDataUpdate(key,data);
    unsigned generation;
    if (!data.readUInt32(generation)) return false;
    if (fd_<0 || generation!=poll_generation_) return true;
    poll();
    if (fd_>=0 && generation==poll_generation_) postPoll();
    return true;
}

void BoostDeck::poll() {
    reapCollector();
    reapTone();
    startVisibleCollector();
    // A bounded non-blocking drain: at most 8 * 512 bytes per UI tick.
    char data[BD_MAX_PACKET];
    for (unsigned n=0;fd_>=0 && n<8;++n) {
        ssize_t k=recv(fd_,data,sizeof data,0);
        if (k<=0) break;
        bd_frame next;
        if (gauges_visible_ && !stopping_ && bd_parse(data,static_cast<size_t>(k),&next) &&
            next.sent_ms && next.sent_ms<=bd_mono_ms() &&
            (!received_ || next.sent_ms>=received_)) {
            frame_=next; received_=next.sent_ms; // queued UDP does not reset sample age
        }
    }
    refresh();
}

void BoostDeck::loadAssignments() {
    static const unsigned char dieselDefaults[kBarCount]={
        BD_BOOST, BD_LOAD, BD_RPM, BD_IAT, BD_TRANS, BD_RAIL,
        BD_MAF, BD_COOLANT, BD_MAP
    };
    diesel_=false;
    for (unsigned i=0;i<kBarCount;++i) signals_[0][i]=static_cast<unsigned char>(i);
    memcpy(signals_[1],dieselDefaults,sizeof dieselDefaults);
    FILE* file=fopen(kAssignments,"rb");
    if (!file) return;
    const unsigned previousSlots=11;
    unsigned char data[3+2*previousSlots];
    const size_t length=fread(data,1,sizeof data,file);
    const bool complete=fgetc(file)==EOF && !ferror(file);
    fclose(file);
    if (!complete || length<3 || data[0]!='B' || data[2]>1) return;
    unsigned stride=0;
    if (data[1]==2 && length==3+sizeof signals_) stride=kBarCount;
    if (data[1]==1 && length==3+2*previousSlots) stride=previousSlots;
    if (!stride) return;
    for (unsigned profile=0;profile<2;++profile)
        for (unsigned i=0;i<kBarCount;++i)
            if (data[3+profile*stride+i]>=BD_COUNT) return;
    diesel_=data[2]!=0;
    for (unsigned profile=0;profile<2;++profile)
        memcpy(signals_[profile],data+3+profile*stride,kBarCount);
}

void BoostDeck::updateAssignments() {
    for (unsigned i=0;i<kBarCount;++i) {
        char name[64];
        snprintf(name,sizeof name,"Gauge %u: %s",i+1,bd_name(signals_[diesel_][i]));
        updateModel(340u+i,bmw::BasicString<char>(name));
        /* The caption is drawn art, not text.  v0.7.4 moved it into a Richtext label,
           which this head unit renders at its own default size, visibly larger than the
           40 px caption box was drawn for, and the platform honours no markup
           (nine syntaxes were probed on the car; every one printed its own tags) and no
           shipped XML carries a font attribute.  Selecting a pre-rendered image by
           signal keeps the original size and still follows a reassignment, the same
           mechanism the 513 bar fills already use. */
        const unsigned signal=signals_[diesel_][i];
        updateModel(370u+i,bmw::ImageID((i==kVerticalSlot ? kCaptionVerticalFirst
                                                          : kCaptionFirst)+signal));
    }
    updateModel(360u,bmw::BasicString<char>(diesel_ ? "Engine profile: Diesel" : "Engine profile: Gasoline"));
    updateModel(5210u,!diesel_);
    updateModel(5211u,diesel_);
    refresh();
}

bool BoostDeck::saveAssignments() {
    unsigned char data[3+sizeof signals_]={'B',2,static_cast<unsigned char>(diesel_)};
    memcpy(data+3,signals_,sizeof signals_);
    return savePersistentBytes(kAssignments,data,sizeof data);
}

void BoostDeck::restartCollector() {
    stopCollector();
    received_=0;
    memset(&frame_,0,sizeof frame_);
    retry_at_=0;
}

void BoostDeck::assignmentsChanged() {
    restartCollector();
    for (unsigned i=0;i<3;++i) alerts_.reset(i);
    updateAssignments();
}

/* ---- Car Data Service as a fallback temperature source ----------------------
   Every reading the collector produces is a UDS request through the diagnostic
   gateway, and a scan tool on the OBD port takes most of them: 94% refused, all of it
   0x21 busy or 0x25 noResponseFromSubnet.  CDS is the same vehicle data arriving from
   the car side and handed to the plugin in-process, with no request of our own, so it
   survives what the gateway cannot.  It carries only coolant and oil -- BMW defines no
   intake-air or gearbox temperature anywhere in CDS -- and at whole-degree resolution
   against the DID's 0.05, which is why it is the fallback and not the primary. */

static void cds_narrow(const bmw::BasicString<unsigned short>& v, char* out, unsigned cap) {
    const unsigned short* p = v.raw();
    unsigned n = 0;
    if (p) {
        for (; n + 1 < cap && p[n]; ++n)
            out[n] = (p[n] < 0x80u) ? static_cast<char>(p[n]) : '?';
    }
    out[n] = '\0';
}

/* {"temperature":{"engine":105,"oil":111}} -- small and fixed enough that finding the
   key and reading the number after it beats carrying a JSON parser into the plugin. */
static bool cds_field(const char* json, const char* key, double* out) {
    const char* p = strstr(json, key);
    if (!p) return false;
    p += strlen(key);
    while (*p == ' ' || *p == ':' || *p == '"') ++p;
    if (*p != '-' && (*p < '0' || *p > '9')) return false;
    *out = atof(p);
    return true;
}

bool BoostDeck::onCdsValue(const bmw::BasicString<unsigned short>& value) {
    (void)value;   /* the value is recorded in invokeCDSUpdate, which also has the name */
    return true;
}

void BoostDeck::cdsAppend(const char* line) {
    if (cds_lines_ >= kCdsLogMaxLines) return;   /* the poll runs for the plugin's life */
    /* The 2 s poll re-reports an unchanged value forever, and in the first capture that
       crowded the probe's own findings out of the cap. Only a changed line is worth a line. */
    if (!strcmp(line, cds_last_)) return;
    snprintf(cds_last_, sizeof cds_last_, "%s", line);
    ++cds_lines_;
    FILE* f = fopen(kCdsLog, "a");
    if (!f) return;
    fputs(line, f);
    fputc('\n', f);
    fclose(f);
}

bool BoostDeck::invokeCDSUpdate(bmw::BasicString<char>& property,
                                bmw::BasicString<unsigned short>& value) {
    /* Static, not on the stack: a registry listing is far larger than a temperature
       reading and the framework thread's stack is not generous.  CDS updates arrive on
       the one dispatcher thread, the assumption most_link.c already makes for reports. */
    static char text[3072];
    char line[3200];
    const char* key = property.raw();
    cds_narrow(value, text, sizeof text);
    if (key && !strcmp(key, "engine.temperature")) {
        const uint64_t now = bd_mono_ms();
        double v;
        if (cds_field(text, "\"oil\"", &v) && v >= kCdsMinTemp)    { cds_oil_ = v;     cds_oil_ms_ = now; }
        if (cds_field(text, "\"engine\"", &v) && v >= kCdsMinTemp) { cds_coolant_ = v; cds_coolant_ms_ = now; }
    }
    snprintf(line, sizeof line, "%lu %s = %s",
             static_cast<unsigned long>(bd_mono_ms()), key ? key : "(null)", text);
    cdsAppend(line);
    return bmw::PluginApp::invokeCDSUpdate(property, value);
}

bool BoostDeck::cdsTemperature(unsigned signal, double* out) const {
    double value; uint64_t stamp;
    if (signal == BD_COOLANT)                              { value = cds_coolant_; stamp = cds_coolant_ms_; }
#ifdef PERF_LAB
    else if (signal == BD_OIL_TEMP_DME || signal == BD_OIL_TEMP) { value = cds_oil_; stamp = cds_oil_ms_; }
#else
    else if (signal == BD_OIL_TEMP_DME)                    { value = cds_oil_;     stamp = cds_oil_ms_; }
#endif
    else return false;
    if (!stamp || bd_mono_ms() - stamp > kCdsStaleMs) return false;
    *out = value;
    return true;
}

void BoostDeck::cdsRead(const char* name) {
    bmw::Delegate<bool, const bmw::BasicString<unsigned short>&> on_value;
    on_value.m_obj = this;
    on_value.m_exec = &bmw::Delegate<bool, const bmw::BasicString<unsigned short>&>
                       ::execImpl<BoostDeck, &BoostDeck::onCdsValue>;
    bmw::BasicString<char> key(name);
    cdsGetPropertyAsync(key, on_value);
}

void BoostDeck::cdsStart() {
    bmw::BasicString<char> key("engine.temperature");
    /* One availability call, not 266: surveying the whole property set synchronously is
       what the watchdog killed the plugin for, and this is the only key we need. */
    if (cdsIsPropertyAvailable(key) == 0u) return;
    bmw::Delegate<bool, const bmw::BasicString<unsigned short>&> on_value;
    on_value.m_obj = this;
    on_value.m_exec = &bmw::Delegate<bool, const bmw::BasicString<unsigned short>&>
                       ::execImpl<BoostDeck, &BoostDeck::onCdsValue>;
    cdsAddPropertyChangedEventHandler(key, 1000u, on_value);
    post(new RepeatingTask(&BoostDeck::cdsReadEntry, this, this, kCdsPollMs, 0u), kCdsPollMs);
    post(new RepeatingTask(&BoostDeck::cdsProbeEntry, this, this, 1000u,
                           (kCdsCandidateCount + 3u) / 4u), 1000u);
}

/* Four keys per tick, not sixteen in a row.  Available ones are read so their payload
   is on record: a key that exists tells us little, what it carries tells us everything. */
void BoostDeck::cdsProbeStep() {
    char line[256];
    for (unsigned n = 0; n < 4u && cds_probe_i_ < kCdsCandidateCount; ++n, ++cds_probe_i_) {
        const char* name = kCdsCandidates[cds_probe_i_];
        bmw::BasicString<char> key(name);          /* the call takes a non-const ref */
        if (cdsIsPropertyAvailable(key) == 0u) continue;
        snprintf(line, sizeof line, "available %s", name);
        cdsAppend(line);
        cdsRead(name);
    }
}

void BoostDeck::cdsProbeEntry(void* self) { static_cast<BoostDeck*>(self)->cdsProbeStep(); }
void BoostDeck::cdsStartEntry(void* self) { static_cast<BoostDeck*>(self)->cdsStart(); }
void BoostDeck::cdsReadEntry(void* self)  { static_cast<BoostDeck*>(self)->cdsRead("engine.temperature"); }

void BoostDeck::refresh() {
    const uint64_t now=bd_mono_ms();
    const uint64_t elapsed=received_ ? now-received_ : static_cast<uint64_t>(BD_STALE_MS);
    updateAlerts(now,elapsed);
    const bool circular=preferences_.choice[BOOST_STYLE]!=0;
    for (unsigned i=0;i<kBarCount;++i) {
        const unsigned signal=signals_[diesel_][i];
        char label[128];
        const bool vertical=i==kVerticalSlot;
        const unsigned steps=vertical ? kVerticalSteps : kDialSteps;
        unsigned image=circular ? kTransparent : vertical ? kVerticalFirst : kBarFirst;
        unsigned dial=circular ? kDialFirst : kTransparent;
        /* value is hoisted out of the condition so the CDS fallback can supply it: the
           gateway refuses oil and coolant while an OBD dongle holds the bus, and CDS
           still serves both. */
        double value;
        bool have=received_ && bd_is_fresh(&frame_,signal,elapsed);
        if (have) value=frame_.value[signal];
        else have=cdsTemperature(signal,&value);
        if (have) {
            const unsigned units=preferences_.units(signal);
            const char *unit=bd_unit_selected(signal,units);
            double reading=bd_display_selected(signal,value,units);
            if (signal==BD_BOOST && fabs(reading)<0.05) reading=0;
            const int decimals=signal==BD_BATTERY || signal==BD_LAMBDA_TARGET ? 2 :
                signal==BD_RPM || signal==BD_RAIL || signal==BD_ETHANOL ? 0 : 1;
            snprintf(label,sizeof label,"%.*f%s%s",decimals,reading,
                     *unit && *unit!='%' ? " " : "",unit);
            const unsigned color=preferences_.color;
            const unsigned palette=color==kMulticolor ? kMulticolor+(i%8) : color;
            const int fill=bd_bar(signal,value);
            if (circular) {
                const unsigned step=(fill*kCircularSteps+500)/1000;
                dial+=1+palette*(kCircularSteps+1)+step;
            } else {
                const unsigned step=(fill*steps+500)/1000;
                if (step) image+=(vertical ? color : palette)*steps+step;
            }
        } else {
            strcpy(label,"--");
        }
        if (image!=images_[i]) {
            updateModel(320u+i,bmw::ImageID(image));
            images_[i]=image;
        }
        if (dial!=dials_[i]) {
            updateModel(330u+i,bmw::ImageID(dial));
            dials_[i]=dial;
        }
        if (strcmp(label,labels_[i])) {
            updateModel(300u+i,bmw::BasicString<char>(label));
            strcpy(labels_[i],label);
        }
    }
}

extern "C" {
PluginAppInfo pluginAppInfo = {1, "BoostDeck", "owner-development", 1,
                              create_app<BoostDeck>, destroy_app};
}
