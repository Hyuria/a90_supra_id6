#include "plugin_factory.h"
#include "diagnostic_worker.h"
#include "diagnostic_gateway.h"
#include "dme_descriptions.h"
#include "dme_text_file.h"
#include <stdint.h>
#include <stdio.h>
#include <sys/wait.h>

namespace {
const unsigned kCodesPollKey = 0x4543504cu;
// Every code is a row of one scrollable list (model 85), each description the row under it. The
// HMI draws rows in a fixed font and cuts them at roughly 34 characters, so a description is its
// own row rather than a column. kMaxCodeRows bounds the table; the worker reports at most 1024
// codes from a 4 KiB reply, far more than any real DME holds.
const unsigned kCodeListModel = 85;
const unsigned kMaxCodeRows = 512;
const char kEngineWorker[] = "/var/opt/hmi/data/ID5/Plugins/EngineCodes/engine-codes-qnx";
// Private English table (T-015), installed by hand beside the plugin; see dme_text_file.h.
const char kDmeTextFile[] = "/var/opt/hmi/data/ID5/Plugins/EngineCodes/dme-texts.tsv";
// A description wraps onto up to kDetailRows rows of kRowChars, each indented by kIndent spaces.
// kRowChars is the ~34 characters Henry saw before a row was cut (2026-12-05), not a measured
// limit; marquee scrolling for longer rows is a later option.
const unsigned kRowChars = 34, kIndent = 3, kDetailRows = 3;

// 1 for a code row (*code set), 0 for any other line, copied as is.
int format_code_line(char* text, size_t size, const char* line, int length, unsigned* code) {
    unsigned status;
    int used=0;
    if (sscanf(line,"%6x  status %2x%n",code,&status,&used)!=2 || used!=length) {
        snprintf(text,size,"%.*s",length,line);
        return 0;
    }
    snprintf(text,size,"%06X   %s",*code,(status & 1u) ? "Active" : (status & 4u) ? "Pending" : "Stored");
    return 1;
}
}

#if defined(__arm__)
typedef char codes_message_size[(sizeof(bmw::Message)==80 && __alignof__(bmw::Message)==8) ? 1 : -1];
#endif

class EngineCodes : public bmw::PluginApp {
    const char* worker_;
    pid_t codes_pid_;
    int codes_fd_;
    char code_result_[4096];
    size_t code_size_;
    unsigned poll_generation_;
    struct dme_text_file texts_;
    bool texts_tried_;

    void startCodes(bool clear);
    void pollCodes();
    void renderCodes();
    void reapWorker() {
        if (codes_pid_<=0) return;
        pid_t ended=waitpid(codes_pid_,0,WNOHANG);
        if (ended==codes_pid_ || (ended<0 && errno==ECHILD)) codes_pid_=-1;
    }
    void stopWorker() {
        ++poll_generation_;
        if (codes_fd_>=0) { close(codes_fd_); codes_fd_=-1; }
        reapWorker();
        if (codes_pid_>0) kill(codes_pid_,SIGTERM);
    }
    void postPoll() {
        bmw::Parcel data;
        data.writeUInt32(kCodesPollKey);
        data.writeUInt32(poll_generation_);
        post(bmw::Message(0x40000003u,data),100u);
    }

public:
    EngineCodes(bmw::IDispatcher& dispatcher, bmw::BasicString<char> name,
                unsigned major, unsigned minor, bmw::RHMIInterfaceVersion version,
                const bmw::Bundle& config, const bmw::Bundle& resources,
                const char* worker=kEngineWorker)
        : PluginApp(dispatcher,name,major,minor,version,config,resources),
          worker_(worker), codes_pid_(-1), codes_fd_(-1), code_size_(0),
          poll_generation_(0), texts_tried_(false) {
        texts_.buffer=0; texts_.entries=0; texts_.count=0;
    }

    virtual ~EngineCodes() { stopWorker(); dme_text_file_free(&texts_); }
    const char* describe(unsigned code) {
        if (!texts_tried_) {          // once per plugin load: a newly installed table needs a restart
            texts_tried_=true;
            dme_text_file_load(&texts_,kDmeTextFile);
        }
        const char* text=dme_text_file_find(&texts_,code);
        return text ? text : dme_code_description(code);
    }
    virtual bool onInit() {
        stopWorker();
        typedef bmw::Delegate<bool,const bmw::Parcel&> Action;
        Action action;
        action.m_obj=this;
        action.m_exec=&Action::execImpl<EngineCodes,&EngineCodes::readEngine>;
        addHandler(23u,action);
        action.m_exec=&Action::execImpl<EngineCodes,&EngineCodes::clearEngine>;
        addHandler(27u,action);
        code_size_=0;
        clearRows();
        updateModel(80u,bmw::BasicString<char>("Select Read engine codes"));
        updateModel(89u,bmw::BasicString<char>("Engine fault memory"));
        updateModel(90u,bmw::BasicString<char>("Clears stored codes and freeze-frame data"));
        if (codes_pid_>0) postPoll();
        return true;
    }
    virtual bool onFinalize() { stopWorker(); return true; }
    virtual bool invokeDataUpdate(unsigned key, const bmw::Parcel& data) {
        if (key!=kCodesPollKey) return PluginApp::invokeDataUpdate(key,data);
        unsigned generation;
        if (!data.readUInt32(generation)) return false;
        if (generation!=poll_generation_) return true;
        pollCodes();
        if (codes_fd_>=0 || codes_pid_>0) postPoll();
        return true;
    }

    bool readEngine(const bmw::Parcel&) { startCodes(false); return true; }
    bool clearEngine(const bmw::Parcel&) { startCodes(true); return true; }
    void clearRows() {
        bmw::Map<unsigned int,bmw::Variant> cells;
        bmw::DataTableBase table(&cells,1);
        updateModel(kCodeListModel,table);
    }
};

void EngineCodes::startCodes(bool clear) {
    reapWorker();
    if (codes_fd_>=0) return;
    if (codes_pid_>0) {
        updateModel(80u,bmw::BasicString<char>("Finishing previous diagnostics. Try again in a moment."));
        return;
    }
    int channel[2];
    if (pipe(channel)<0) {
        updateModel(80u,bmw::BasicString<char>("Could not start diagnostics"));
        return;
    }
    const DiagnosticGateway gateway("/var/opt/hmi/data/ID5/Plugins/" "EngineCodes" "/gateway-ip.txt");
    const DiagnosticTransport transport("/var/opt/hmi/data/ID5/Plugins/" "EngineCodes" "/transport.txt");
    const char *args[]={worker_,"--host",gateway.host(),"--transport",transport.mode(),
                        clear ? "--clear" : "--codes",0};
    if (fcntl(channel[0],F_SETFL,O_NONBLOCK)>=0 &&
        fcntl(channel[0],F_SETFD,FD_CLOEXEC)>=0 && fcntl(channel[1],F_SETFD,FD_CLOEXEC)>=0)
        codes_pid_=launch(args,channel[1]);
    close(channel[1]);
    if (codes_pid_<0) {
        close(channel[0]);
        updateModel(80u,bmw::BasicString<char>("Could not start diagnostics"));
        return;
    }
    codes_fd_=channel[0];
    code_size_=0;
    code_result_[0]=0;
    clearRows();
    updateModel(80u,bmw::BasicString<char>(clear ? "Clearing engine codes..." : "Reading codes..."));
    postPoll();
}

void EngineCodes::pollCodes() {
    if (codes_fd_>=0) {
        ssize_t n=read(codes_fd_,code_result_+code_size_,sizeof code_result_-1-code_size_);
        if (n>0) {
            code_size_+=static_cast<size_t>(n);
            code_result_[code_size_]=0;
            return;
        }
        if (n<0 && (errno==EAGAIN || errno==EWOULDBLOCK || errno==EINTR)) return;
        close(codes_fd_);
        codes_fd_=-1;
        if (code_size_) renderCodes();
        else updateModel(80u,bmw::BasicString<char>("No diagnostic result returned"));
    }
    reapWorker();
}

static void putRow(bmw::Map<unsigned int,bmw::Variant>& cells, unsigned row, const char* text) {
    bmw::Variant& cell=cells[row];                 // one column: the cell key is the row
    delete cell.m_impl;                            // a fresh cell holds no container
    cell.m_impl=new bmw::Variant::ObjectContainer<bmw::BasicString<char> >(bmw::BasicString<char>(text));
}

namespace {
struct DetailRows { bmw::Map<unsigned int,bmw::Variant>* cells; unsigned* rows; };
void putDetailRow(void* ctx, const char* text, unsigned length) {
    DetailRows* d=static_cast<DetailRows*>(ctx);
    char indented[64];
    snprintf(indented,sizeof indented,"%*s%.*s",(int)kIndent,"",(int)length,text);
    putRow(*d->cells,(*d->rows)++,indented);
}
}

void EngineCodes::renderCodes() {
    if (!code_size_) return;
    const char *first=strchr(code_result_,'\n');
    char text[160];
    int header=first ? static_cast<int>(first-code_result_) : static_cast<int>(code_size_);
    if (header>110) header=110;
    snprintf(text,sizeof text,"%.*s",header,code_result_);
    updateModel(80u,bmw::BasicString<char>(text));
    bmw::Map<unsigned int,bmw::Variant> cells;
    bmw::DataTableBase table(&cells,1);
    unsigned rows=0;
    for (const char *line=first ? first+1 : ""; *line && rows+1+kDetailRows<=kMaxCodeRows;) {
        const char *end=strchr(line,'\n');
        int length=end ? static_cast<int>(end-line) : static_cast<int>(strlen(line));
        unsigned code=0;
        const int is_code=format_code_line(text,sizeof text,line,length,&code);
        if (text[0]) putRow(cells,rows++,text);
        if (is_code) {
            DetailRows detail={&cells,&rows};
            dme_text_wrap(describe(code),kRowChars-kIndent,kDetailRows,putDetailRow,&detail);
        }
        line=end ? end+1 : "";
    }
    updateModel(kCodeListModel,table);
}

extern "C" {
PluginAppInfo pluginAppInfo = {1, "EngineCodes", "owner-development", 1,
                              create_app<EngineCodes>, destroy_app};
}
