#ifndef BOOST_PREFERENCES_H
#define BOOST_PREFERENCES_H

#include "gauge_preferences.h"
#include "gauge_core.h"

enum BoostSetting {
    BOOST_PRESSURE, BOOST_SPEED, BOOST_TEMPERATURE, BOOST_STYLE,
    BOOST_CHIME, BOOST_COOLANT_ALERT, BOOST_OIL_TEMP_ALERT, BOOST_OIL_PRESSURE_ALERT,
    BOOST_IAT_ALERT, BOOST_TYRE_LOW_ALERT, BOOST_TYRE_HIGH_ALERT, BOOST_TYRE_TEMP_ALERT,
    BOOST_SETTING_COUNT
};
/* Settings written by v2 builds: everything before the IAT and tyre alerts. */
enum { BOOST_V2_SETTING_COUNT = BOOST_IAT_ALERT };

static const unsigned char kBoostChoices[] = {3, 2, 2, 2, 2, 10, 10, 6, 10, 10, 10, 10};
typedef char boost_choices_cover_settings[(sizeof kBoostChoices == BOOST_SETTING_COUNT) ? 1 : -1];

/* Alerts, indexed by row - BOOST_COOLANT_ALERT. Each fires when its value crosses the
   threshold (below it for the "low" ones) for 1.2 s and clears with a margin of hysteresis.
   Internal units: temperatures in C, oil pressure in bar, tyre pressures in psi. */
enum BoostAlarm {
    ALARM_COOLANT, ALARM_OIL_TEMP, ALARM_OIL_PRESSURE, ALARM_IAT,
    ALARM_TYRE_LOW, ALARM_TYRE_HIGH, ALARM_TYRE_TEMP, ALARM_COUNT
};
typedef char boost_alarms_cover_rows[(ALARM_COUNT == BOOST_SETTING_COUNT - BOOST_COOLANT_ALERT) ? 1 : -1];
inline bool boostAlarmIsLow(unsigned alarm) { return alarm==ALARM_OIL_PRESSURE || alarm==ALARM_TYRE_LOW; }
inline bool boostAlarmIsTyre(unsigned alarm) { return alarm>=ALARM_TYRE_LOW && alarm<=ALARM_TYRE_TEMP; }
inline double boostAlarmMargin(unsigned alarm) {
    if (alarm==ALARM_OIL_PRESSURE) return 0.2;                        // bar
    if (alarm==ALARM_TYRE_LOW || alarm==ALARM_TYRE_HIGH) return 1.0;  // psi
    return 3.0;                                                       // C
}

struct BoostPreferences {
    unsigned color;
    unsigned char choice[BOOST_SETTING_COUNT];

    BoostPreferences() : color(0) {
        for (unsigned i=0; i<BOOST_SETTING_COUNT; ++i) choice[i]=0;
    }

    void load(const char* path, unsigned colors) {
        FILE* file=fopen(path,"rb");
        if (!file) return;
        unsigned char data[3+BOOST_SETTING_COUNT];
        size_t length=fread(data,1,sizeof data,file);
        bool complete=fgetc(file)==EOF && !ferror(file);
        fclose(file);
        if (!complete || length<4 || data[0]!='G' || data[2]>=colors) return;
        if (data[1]==1 && length==4 && data[3]<=1) {
            color=data[2];
            choice[BOOST_PRESSURE]=choice[BOOST_SPEED]=choice[BOOST_TEMPERATURE]=data[3];
        } else if ((data[1]==2 && length==3+BOOST_V2_SETTING_COUNT) ||
                   (data[1]==3 && length==sizeof data)) {
            // v2 files predate the IAT and tyre alerts; those rows start Off.
            const unsigned stored=data[1]==2 ? static_cast<unsigned>(BOOST_V2_SETTING_COUNT)
                                             : static_cast<unsigned>(BOOST_SETTING_COUNT);
            // Earlier beta builds offered pressure thresholds of up to 60 psi.
            unsigned char& floor=data[3+BOOST_OIL_PRESSURE_ALERT];
            const unsigned char maximum=kBoostChoices[BOOST_OIL_PRESSURE_ALERT]-1;
            if (floor>maximum && floor<=12) floor=maximum;
            for (unsigned i=0; i<stored; ++i)
                if (data[3+i]>=kBoostChoices[i]) return;
            color=data[2];
            for (unsigned i=0; i<BOOST_SETTING_COUNT; ++i) choice[i]=i<stored ? data[3+i] : 0;
        }
    }

    bool save(const char* path) const {
        unsigned char data[3+BOOST_SETTING_COUNT]={'G',3,static_cast<unsigned char>(color)};
        for (unsigned i=0; i<BOOST_SETTING_COUNT; ++i) data[3+i]=choice[i];
        return savePersistentBytes(path,data,sizeof data);
    }

    int units(unsigned signal) const {
        if (signal==BD_SPEED) return choice[BOOST_SPEED];
        if (bd_is_pressure(signal)) return choice[BOOST_PRESSURE];
        return choice[BOOST_TEMPERATURE];
    }
};

/* Option 1..9 (0 is Off). Thresholds are chosen in the units the driver reads -- whole
   Fahrenheit, whole psi -- and converted to the internal unit here. */
inline double boostAlertThreshold(unsigned alarm, unsigned option) {
    const double step=option-1.0;
    switch (alarm) {
    case ALARM_OIL_PRESSURE: return option*5.0/14.5037738;      // psi floor converted to bar
    case ALARM_IAT:          return (110.0+10.0*step-32.0)/1.8;   // 110..190 F
    case ALARM_TYRE_LOW:     return 20.0+2.0*step;                // 20..36 psi
    case ALARM_TYRE_HIGH:    return 34.0+2.0*step;                // 34..50 psi
    case ALARM_TYRE_TEMP:    return (140.0+10.0*step-32.0)/1.8;   // 140..220 F
    default:                 return (220.0+5.0*step-32.0)/1.8;    // coolant, oil: 220..260 F
    }
}

class BoostAlerts {
    uint64_t since_[ALARM_COUNT];
    bool latched_[ALARM_COUNT];
public:
    BoostAlerts() { for (unsigned i=0;i<ALARM_COUNT;++i) reset(i); }
    void reset(unsigned i) { if (i<ALARM_COUNT) { since_[i]=0; latched_[i]=false; } }

    bool evaluate(unsigned i, bool enabled, bool fresh, double value,
                  double threshold, uint64_t sample, bool& entered) {
        entered=false;
        if (i>=ALARM_COUNT) return false;
        if (!enabled) { reset(i); return false; }
        if (!fresh) { since_[i]=0; return false; }
        const bool low=boostAlarmIsLow(i);
        const double margin=boostAlarmMargin(i);
        if (latched_[i]) {
            const bool recovered=low ? value>=threshold+margin : value<=threshold-margin;
            if (recovered) reset(i);
        } else if (low ? value<threshold : value>=threshold) {
            if (!since_[i]) since_[i]=sample;
            if (sample>=since_[i] && sample-since_[i]>=1200) entered=latched_[i]=true;
        } else since_[i]=0;
        return latched_[i];
    }
};

#endif
