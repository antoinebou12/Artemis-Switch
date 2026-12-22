#!/usr/bin/env python3
"""Run production lifecycle, input, and decoder methods with host fixtures.

Extract methods to avoid linking UI, network, and console SDKs. Class
declarations come from the real headers; external services are stubbed.
This tests ordering/lifetime behavior, not console sleep services.

Artemis keeps the upstream method bodies in *Legacy.inc and never reconnects
from a callback: a restart waits for processPendingRestart() and a dropped
connection only marks the session terminated.
"""

import re
import shutil
import subprocess
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


def method(source, signature):
    start = source.index(signature)
    opening = source.index("{", start)
    depth = 1
    end = opening + 1
    while depth:
        depth += (source[end] == "{") - (source[end] == "}")
        end += 1
    return source[start:end]


FIXTURE = r"""
#include <atomic>
#include <cassert>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
static const auto mainThread = std::this_thread::get_id();
static std::vector<std::string> events;
static int starts=0, draws=0, decoderCleanups=0, audioCleanups=0;
namespace brls {
struct Logger { template<class... T> static void info(T...) {} };
static std::mutex queueMutex;
static std::vector<std::function<void()>> queue;
void sync(std::function<void()> fn) {
    std::lock_guard<std::mutex> lock(queueMutex);queue.push_back(fn);
}
void drain() {
    std::vector<std::function<void()>> pending;
    {std::lock_guard<std::mutex> lock(queueMutex);pending.swap(queue);}
    for(auto& fn:pending)fn();
}
}
struct VideoDecodeStats {};
struct VideoRenderStats {};
struct NVGcontext {};
struct AVFrame {};
struct STREAM_CONFIGURATION {};
struct CONNECTION_LISTENER_CALLBACKS {};
struct DECODER_RENDERER_CALLBACKS {};
struct AUDIO_RENDERER_CALLBACKS {};
struct OPUS_MULTISTREAM_CONFIGURATION {};
using POPUS_MULTISTREAM_CONFIGURATION=OPUS_MULTISTREAM_CONFIGURATION*;
using PDECODE_UNIT=void*;
template<class T> struct GSResult {
    bool ok; static GSResult success(T){return {true};}
    static GSResult failure(const char*){return {false};}
    bool isSuccess()const{return ok;}
};
template<class T> using ServerCallback=const std::function<void(GSResult<T>)>;
struct IFFmpegVideoDecoder {
    virtual ~IFFmpegVideoDecoder()=default;
    void cleanup(){++decoderCleanups;}
    VideoDecodeStats stats;
    VideoDecodeStats* video_decode_stats(){return &stats;}
};
struct IVideoRenderer {
    virtual ~IVideoRenderer()=default;
    VideoRenderStats stats;
    void invalidateHardwareResources(){
        assert(std::this_thread::get_id()==mainThread);events.push_back("invalidate");
    }
    void draw(NVGcontext*,int,int,AVFrame*,int){++draws;}
    VideoRenderStats* video_render_stats(){return &stats;}
};
struct IAudioRenderer {virtual ~IAudioRenderer()=default;void cleanup(){++audioCleanups;}};
struct MoonlightSessionDecoderAndRenderProvider {
    IFFmpegVideoDecoder* video_decoder(){return new IFFmpegVideoDecoder;}
    IVideoRenderer* video_renderer(){return new IVideoRenderer;}
    IAudioRenderer* audio_renderer(){return new IAudioRenderer;}
};
struct GameStreamClient {
    static GameStreamClient& instance(){static GameStreamClient c;return c;}
    template<class F> void quit(const std::string&,F){}
    void quitNow(const std::string&){}
};
struct MoonlightInputManager {
    static MoonlightInputManager& instance(){static MoonlightInputManager i;return i;}
    void resetControllerState(){}
    void resetForNewSession(){}
};
struct APOLLO_LAUNCH_OPTIONS {std::string appUuid;};
static const std::string ApolloRemoteInputUuid="remote-input";
namespace artemis::streaming {
struct FramePipelineTelemetry {
    struct Snapshot {double renderMsP95=0,gpuSubmitMsP95=0;bool havePresentCostSamples=false;};
    static FramePipelineTelemetry& instance(){static FramePipelineTelemetry t;return t;}
    Snapshot snapshot(){return {};}
};
}
struct AVFrameHolder {
    static AVFrameHolder& instance(){static AVFrameHolder h;return h;}
    template<class F> void get(F fn,bool* consumed){
        AVFrame f;*consumed=true;fn(&f);
    }
    void updatePresentCostMs(double,double,bool){}
};
struct Switch2VulkanContext {
    static Switch2VulkanContext* current(){static Switch2VulkanContext c;return &c;}
    void videoFrameChanged(bool consumed){assert(consumed);}
    void setDockedHighRefresh(bool enabled){dockedHighRefresh=enabled;}
    bool dockedHighRefresh=false;
};
static void (*stopCallbacks)()=nullptr;
void LiStopConnection(){
    assert(std::this_thread::get_id()==mainThread);events.push_back("stop");
    if(stopCallbacks)stopCallbacks();
}
uint64_t LiGetMillis(){return 1000;}
#define ML_ERROR_NO_VIDEO_TRAFFIC -100
#include "StreamDisconnectPolicy.hpp"
#include "StreamFailure.hpp"
"""

SCENARIOS = r"""
static bool failStart=false;
void MoonlightSession::start(ServerCallback<bool> cb,bool sunshine) {
    if(failStart){cb(GSResult<bool>::failure("no answer"));return;}
    ++starts;events.push_back("start");m_is_sunshine=sunshine;
    connection_started();cb(GSResult<bool>::success(true));
}
int main() {
    MoonlightSessionDecoderAndRenderProvider provider;
    MoonlightSession::set_provider(&provider);
    // Like moonlight-common-c, clean up from inside LiStopConnection().
    stopCallbacks=[]{
        MoonlightSession::video_decoder_cleanup();MoonlightSession::audio_renderer_cleanup();
    };
    auto* old=new MoonlightSession("host",1);
    std::thread([]{MoonlightSession::connection_terminated(-1);}).join();
    assert(events.empty()); // worker only posts work
    delete old;
    auto* s=new MoonlightSession("host",1);
    MoonlightSession::connection_started();
    brls::drain();assert(events.empty()); // stale termination cannot reach s

    using Events=std::vector<std::string>;
    std::thread([]{
        MoonlightSession::requestRestart();MoonlightSession::requestRestart();
    }).join();
    brls::drain();assert(events.empty()); // teardown waits for the UI frame
    s->processPendingRestart();s->processPendingRestart();
    assert((events==Events{"invalidate","stop","start"}));
    assert(starts==1); // duplicate requests make one reconnect
    assert(decoderCleanups==1&&audioCleanups==1);

    events.clear();s->set_suspended(true);
    std::thread([]{MoonlightSession::requestRestart();}).join();
    brls::drain();s->processPendingRestart();s->draw(nullptr,1280,720);
    assert(events.empty()&&draws==0); // no GPU or teardown while asleep
    s->set_suspended(false);s->processPendingRestart();s->draw(nullptr,1280,720);
    assert((events==Events{"invalidate","stop","start"}));
    assert(starts==2&&draws==1);

    events.clear();s->set_suspended(true);s->set_suspended(false);
    s->draw(nullptr,1280,720);s->draw(nullptr,1280,720);
    assert((events==Events{"invalidate"}));
    assert(draws==3); // resume without a drop invalidates once, without reconnect

    events.clear();MoonlightSession::requestRestart();s->stop(false);
    brls::drain();s->processPendingRestart();
    assert((events==Events{"invalidate","stop"}));
    // The callbacks find the session through the active pointer, so stop()
    // must not clear it before LiStopConnection() has run them.
    assert(decoderCleanups==3&&audioCleanups==3);
    assert(MoonlightSession::activeSession()==nullptr);
    assert(starts==2);s->stop(false);assert(events.size()==2);
    s->draw(nullptr,1280,720);assert(draws==3);
    MoonlightSession::connection_started();
    assert(!s->is_active()); // a late callback cannot revive a stopped session
    Switch2VulkanContext::current()->dockedHighRefresh=true;
    delete s;
#ifdef __SWITCH2__
    assert(!Switch2VulkanContext::current()->dockedHighRefresh); // menus go back to the console's mode
#endif

    old=new MoonlightSession("host",1);
    MoonlightSession::requestRestart();delete old;
    s=new MoonlightSession("host",1);events.clear();brls::drain();
    MoonlightSession::connection_started();s->processPendingRestart();
    assert(events.empty()); // stale decoder reconnect cannot reach a new session

    std::thread([]{MoonlightSession::connection_terminated(-1);}).join();
    assert(!s->is_terminated());brls::drain();
    s->processPendingRestart();s->draw(nullptr,1280,720);
    assert(events.empty()&&starts==2&&draws==3); // a drop ends the stream
    assert(s->is_terminated()&&!s->is_active()&&s->termination_error()==-1);
    delete s;
    s=new MoonlightSession("host",1);

    MoonlightSession::connection_started();
    MoonlightSession::connection_terminated(0);brls::drain();
    assert(s->is_terminated()&&s->termination_error()==0); // a normal end has nothing to explain
    delete s;
    s=new MoonlightSession("host",1);

    MoonlightSession::connection_started();
    std::thread([]{
        MoonlightSession::connection_terminated(ML_ERROR_NO_VIDEO_TRAFFIC);
    }).join();
    brls::drain();
    assert(events.empty()&&starts==2); // no video at all is reported, not retried
    assert(s->is_terminated()&&s->termination_error()==ML_ERROR_NO_VIDEO_TRAFFIC);
    delete s;
    s=new MoonlightSession("host",1);

    MoonlightSession::connection_started();failStart=true;
    MoonlightSession::requestRestart();brls::drain();s->processPendingRestart();
    assert(s->is_terminated()&&!s->is_active()); // a failed reconnect is reported too
    assert(s->termination_error()==artemis::streaming::kReconnectFailed);
    delete s;
}
"""

CONTROLLERS = r"""
#include <array>
#include <atomic>
#include <cassert>
#include <chrono>
#include <cstdint>
#include <functional>
#include <map>
#include <mutex>
#include <optional>
#include <thread>
#include <utility>
constexpr int GAMEPADS_MAX=5;
constexpr uint8_t LI_CTYPE_UNKNOWN=0,LI_CTYPE_XBOX=1,LI_CTYPE_PS=2,LI_CTYPE_NINTENDO=3;
constexpr uint32_t SUPPORTED_BUTTONS=0x7FF;
constexpr uint16_t CONTROLLER_CAPABILITIES=7;
static unsigned connectedMask=1;
static int arrivals=0,states=0,removals=0,failArrival=0;
static uint8_t lastControllerType=0xFF;
namespace brls {
struct Point {float x=0,y=0;};
struct PanGestureStatus {};
enum ControllerButton {_BUTTON_MAX=32};
enum BrlsKeyboardScancode {};
struct ControllerState {};
struct Logger {
    template<class... T> static void info(T...){}
    template<class... T> static void debug(T...){}
    template<class... T> static void warning(T...){}
};
struct Input {
    std::array<uint16_t, 4> motors[GAMEPADS_MAX] = {};
    std::function<void()> beforeRumble;
    int rumbleCalls = 0;
    unsigned getControllersConnectedMask(){return connectedMask;}
    void sendRumble(unsigned short pad, uint16_t low, uint16_t high, uint16_t left, uint16_t right) {
        beforeRumble();
        motors[pad] = {low, high, left, right};
        ++rumbleCalls;
    }
};
struct Platform {Input input;Input* getInputManager(){return &input;}};
struct Application {static Platform* getPlatform(){static Platform p;return &p;}};
}
using namespace brls;
#include "../features/input/ControllerBattery.hpp"
#include "../features/input/HeldButtonGuard.hpp"
namespace artemis::input {
struct ControllerDiagnostics {
    static ControllerDiagnostics& instance(){static ControllerDiagnostics d;return d;}
    template<class... T> void recordController(T...){}
    template<class... T> void recordRumble(T...){}
    void disconnectFrom(int slot){firstFree=slot;}
    int firstFree=-1;
};
}
static uint64_t steadyNowMs(){return 1;}
enum AppletOperationMode {AppletOperationMode_Handheld};
static AppletOperationMode appletGetOperationMode(){return AppletOperationMode_Handheld;}
template<class T> class Singleton {};
struct Settings {
    static Settings& instance() { static Settings settings; return settings; }
    float get_rumble_force() const { return 1.0f; }
    ReportedControllerType controllerType = ReportedControllerType::AUTOMATIC;
    ReportedControllerType reported_controller_type() const { return controllerType; }
};
template<class... T> int LiSendControllerArrivalEvent(int,short,uint8_t type,T...){
    lastControllerType=type;
    ++arrivals;return failArrival ? --failArrival,-1 : 0;
}
template<class... T> int LiSendMultiControllerEvent(int i,int mask,T...){
    ++states;removals+=!(mask&(1<<i));return 0;
}
static bool sent(int a,int s,int r){
    bool same=arrivals==a&&states==s&&removals==r;
    arrivals=states=removals=0;return same;
}
"""

CONTROLLER_SCENARIOS = r"""
MoonlightInputManager::MoonlightInputManager(){}
GamepadState MoonlightInputManager::getControllerState(int,bool){return {};}
static int batteryPolls=0;
void MoonlightInputManager::handleControllerBattery(int,uint64_t){++batteryPolls;}

static void checkRumble(MoonlightInputManager& input) {
    auto& device = *Application::getPlatform()->getInputManager();
    device.beforeRumble = [&input] {
        // A second thread must be excluded until the hardware send returns.
        std::thread contender([&input] {
            const bool acquired = input.rumbleMutex.try_lock();
            if (acquired)
                input.rumbleMutex.unlock();
            assert(!acquired);
        });
        contender.join();
    };
    input.handleRumble(0, 100, 200);
    input.handleRumbleTriggers(0, 300, 400);
    input.handleRumble(0, 500, 600);
    assert((device.motors[0] == std::array<uint16_t, 4>{500, 600, 300, 400}));

    input.setRumbleEnabled(false);
    assert(device.motors[0] == (std::array<uint16_t, 4>{}));
    const int pausedCalls = device.rumbleCalls;
    input.handleRumble(0, 100, 200);
    input.handleRumbleTriggers(0, 300, 400);
    assert(device.rumbleCalls == pausedCalls);
    input.setRumbleEnabled(true);
    input.handleRumbleTriggers(0, 0, 0);
    assert((device.motors[0] == std::array<uint16_t, 4>{100, 200, 0, 0}));
}

int main(){
    MoonlightInputManager input;
    checkRumble(input);
    // A new stream frees every pad, then announces player 1 and sends its state.
    input.handleControllers(false);assert(sent(1,GAMEPADS_MAX+1,GAMEPADS_MAX));
    assert(lastControllerType==LI_CTYPE_UNKNOWN); // the host decides by default
    // Each new stream announces the type chosen in the settings.
    const std::pair<ReportedControllerType, uint8_t> types[] = {
        {ReportedControllerType::XBOX, LI_CTYPE_XBOX},
        {ReportedControllerType::PLAYSTATION, LI_CTYPE_PS},
        {ReportedControllerType::NINTENDO, LI_CTYPE_NINTENDO},
        {ReportedControllerType::AUTOMATIC, LI_CTYPE_UNKNOWN}};
    for (const auto& [type, wire] : types) {
        Settings::instance().controllerType=type;
        input.resetControllerState();input.handleControllers(false);
        assert(sent(1,GAMEPADS_MAX+1,GAMEPADS_MAX));
        assert(lastControllerType==wire);
        assert(reported_controller_type_from_int(wire)==type);
    }
    // Hand-edited or newer files fall back to automatic.
    for (long long bad : {-1LL, 4LL, 1LL << 32, (1LL << 32) + 1})
        assert(reported_controller_type_from_int(bad)==ReportedControllerType::AUTOMATIC);
    input.handleControllers(false);assert(sent(0,0,0));
    input.resetControllerState();input.handleControllers(false);
    assert(sent(1,GAMEPADS_MAX+1,GAMEPADS_MAX)); // neutral buttons, new stream
    input.resetControllerState();failArrival=1;input.handleControllers(false);
    assert(sent(1,GAMEPADS_MAX,GAMEPADS_MAX));
    input.handleControllers(false);assert(sent(1,0,0)); // retried
    connectedMask=0b011;input.handleControllers(false);assert(sent(1,0,0));
    // Player 2 leaves and player 3 arrives: only player 2 is removed.
    connectedMask=0b101;input.handleControllers(false);assert(sent(1,1,1));
    // Player 1 stays on the host with nothing connected.
    connectedMask=0;input.handleControllers(false);assert(sent(0,1,1));
    connectedMask=0x7F;input.handleControllers(false);
    assert(sent(GAMEPADS_MAX-1,0,0)); // a fifth pad gets its bit, nothing past it
    // Diagnostics and battery reports follow the mask, gaps included.
    connectedMask=0b101;batteryPolls=0;input.handleControllers(false);
    assert(batteryPolls==2);
    assert(artemis::input::ControllerDiagnostics::instance().firstFree==3);
}
"""

TERMINATION = r"""
#include <atomic>
#include <cassert>
#include <thread>
#include <vector>
using std::memory_order_acq_rel;
using ThreadEntry=void(*)(void*);
struct PLT_THREAD {std::thread thread;};
static std::atomic<bool> alreadyTerminated{false},ConnectionInterrupted{false};
static PLT_THREAD terminationCallbackThread;
static int terminationCallbackErrorCode,joins=0,detaches=0,failCreate=0;
static std::atomic<int> callbacks{0};
static void (*originalTerminationCallback)(int)=[](int err){assert(err==-7);++callbacks;};
int PltCreateThread(const char*,ThreadEntry fn,void* ctx,PLT_THREAD* thread){
    if(failCreate)return -1;
    thread->thread=std::thread(fn,ctx);return 0;
}
void PltJoinThread(PLT_THREAD* thread){++joins;thread->thread.join();}
void PltDetachThread(PLT_THREAD* thread){++detaches;thread->thread.join();}
void Limelog(const char*,...){}
#define LC_ASSERT(x) ((void)0)
"""

TERMINATION_SCENARIOS = r"""
int main(){
    std::vector<std::thread> workers;
    for(int i=0;i<16;++i)workers.emplace_back([]{ClInternalConnectionTerminated(-7);});
    for(auto& thread:workers)thread.join();
    assert(callbacks==1&&joins==1&&detaches==0);
    alreadyTerminated=false;ConnectionInterrupted=true;
    ClInternalConnectionTerminated(-7);assert(callbacks==1);
    alreadyTerminated=false;ConnectionInterrupted=false;failCreate=1;
    ClInternalConnectionTerminated(-7);assert(joins==1&&detaches==0);
}
"""

FFMPEG = r"""
#include <algorithm>
#include <cassert>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <vector>
constexpr int DR_OK=0,DR_NEED_IDR=-1,AV_INPUT_BUFFER_PADDING_SIZE=64;
struct AVFrame {};struct AVPacket {int64_t pts;};struct AVBufferRef {};struct AVCodec {};
struct AVCodecContext {};
enum AVCodecID {AV_CODEC_ID_NONE};
struct LENTRY {LENTRY* next;char* data;int length;};
using PLENTRY=LENTRY*;
struct DECODE_UNIT {
    int fullLength;PLENTRY bufferList;uint32_t frameNumber;uint64_t receiveTimeUs;uint64_t presentationTimeUs;
};
using PDECODE_UNIT=DECODE_UNIT*;
static int decodedResult=1,decodeCalls=0,flushes=0,restarts=0;
static uint64_t nowUs=1000000;
uint64_t LiGetMillis(){return nowUs/1000;}
uint64_t LiGetMicroseconds(){return nowUs;}
void avcodec_flush_buffers(AVCodecContext*){++flushes;}
struct MoonlightSession {static void requestRestart(){++restarts;}};
namespace artemis::streaming {
struct FramePipelineTelemetry {
    static FramePipelineTelemetry& instance(){static FramePipelineTelemetry t;return t;}
    template<class... T> void noteFirstPacket(T...){}
    template<class... T> void noteDecodedFrame(T...){}
    struct Snapshot {float clientPipelineMs=0,queueWaitMs=0;};
    Snapshot snapshot(){return {};}
};
}
namespace brls {struct Logger {
    template<class... T> static void info(T...){}
    template<class... T> static void error(T...){}
};}
"""

FFMPEG_SCENARIOS = r"""
FFmpegVideoDecoder::FFmpegVideoDecoder(){
    m_decoder_ready=true;m_stream_fps=60;
    static AVCodecContext context;m_decoder_context=&context;
    static AVPacket packet;m_packet=&packet;
}
FFmpegVideoDecoder::~FFmpegVideoDecoder(){free(m_ffmpeg_buffer);}
int FFmpegVideoDecoder::setup(int,int,int,int,void*,int){return 0;}
void FFmpegVideoDecoder::cleanup(){}
int FFmpegVideoDecoder::capabilities()const{return 0;}
VideoDecodeStats* FFmpegVideoDecoder::video_decode_stats(){return &m_video_decode_stats_cache;}
int FFmpegVideoDecoder::decode(char* data,int length){
    ++decodeCalls;nowUs+=250;
    for(int i=0;i<AV_INPUT_BUFFER_PADDING_SIZE;++i)assert(data[length+i]==0);
    return decodedResult;
}
int main(){
    FFmpegVideoDecoder d;
    assert(d.submit_decode_unit(nullptr)==DR_NEED_IDR);
    std::vector<char> bytes(2*1024*1024,42);
    LENTRY entry{nullptr,bytes.data(),int(bytes.size())};
    DECODE_UNIT unit{entry.length,&entry,1,LiGetMicroseconds(),0};
    assert(d.submit_decode_unit(&unit)==DR_OK&&decodeCalls==1);
    assert(d.m_ffmpeg_buffer_capacity>=bytes.size());
    assert(std::memcmp(d.m_ffmpeg_buffer,bytes.data(),bytes.size())==0);
    entry.length++;assert(d.submit_decode_unit(&unit)==DR_NEED_IDR&&decodeCalls==1);
    entry.length-=2;assert(d.submit_decode_unit(&unit)==DR_NEED_IDR&&decodeCalls==1);
    entry.length++;decodedResult=-1;
    for(int i=0;i<9;++i){++unit.frameNumber;assert(d.submit_decode_unit(&unit)==DR_NEED_IDR);}
    assert(flushes==9&&restarts==0);++unit.frameNumber;
    assert(d.submit_decode_unit(&unit)==DR_NEED_IDR&&restarts==1);
    for(int i=0;i<5;++i){++unit.frameNumber;d.submit_decode_unit(&unit);}
    assert(restarts==1); // persistent errors queue only one reconnect per setup
    decodedResult=1;++unit.frameNumber;assert(d.submit_decode_unit(&unit)==DR_OK);
    assert(d.m_consecutive_decode_errors==0);
}
"""


def stripped_header(path):
    return re.sub(r"^#(?:include|pragma)[^\n]*\n", "", path.read_text(), flags=re.M)


def main():
    cxx = shutil.which("c++") or shutil.which("g++")
    if not cxx:
        raise SystemExit("A host C++ compiler is required for lifecycle tests")
    source = (ROOT / "app/src/streaming/MoonlightSessionLegacy.inc").read_text()
    header = stripped_header(ROOT / "app/src/streaming/MoonlightSession.hpp")
    globals_ = source[source.index("int m_video_format;"):source.index("MoonlightSession* MoonlightSession::activeSession()")]
    signatures = (
        "MoonlightSession* MoonlightSession::activeSession()",
        "void MoonlightSession::requestRestart()",
        "void MoonlightSession::set_provider(",
        "MoonlightSession::MoonlightSession(",
        "MoonlightSession::~MoonlightSession()",
        "void MoonlightSession::connection_started()",
        "void MoonlightSession::video_decoder_cleanup()",
        "void MoonlightSession::audio_renderer_cleanup()",
        "void MoonlightSession::connection_terminated(",
        "void MoonlightSession::handle_connection_terminated(",
        "void MoonlightSession::stop(",
        "void MoonlightSession::restart()",
        "void MoonlightSession::processPendingRestart()",
        "void MoonlightSession::restartWithApolloOptions(",
        "void MoonlightSession::set_suspended(",
        "void MoonlightSession::draw(",
    )
    harness = FIXTURE + "\n#define private public\n" + header
    harness += "\n#undef private\n" + globals_
    harness += "\n".join(method(source, signature) for signature in signatures)
    harness += SCENARIOS
    input_source = (ROOT / "app/src/streaming/InputManagerLegacy.inc").read_text()
    settings_header = (ROOT / "app/src/utils/Settings.hpp").read_text(encoding="utf-8")
    controllers = re.search(
        r"enum class ReportedControllerType[^}]*};", settings_header
    ).group(0) + "\n"
    controllers += method(
        settings_header, "inline ReportedControllerType reported_controller_type_from_int(")
    controllers += CONTROLLERS + "\n#define private public\n"
    controllers += stripped_header(ROOT / "app/src/streaming/InputManager.hpp")
    controllers += "\n#undef private\n"
    controllers += method(input_source, "void MoonlightInputManager::handleControllers(")
    controllers += method(input_source, "short MoonlightInputManager::connectedControllers(")
    for signature in ("handleRumble(", "handleRumbleTriggers(", "setRumbleEnabled(",
                      "forgetBattery("):
        controllers += method(input_source, "void MoonlightInputManager::" + signature)
    controllers += CONTROLLER_SCENARIOS
    library = (ROOT / "extern/moonlight-common-c/src/Connection.c").read_text()
    termination = TERMINATION
    termination += method(library, "static void terminationCallbackThreadFunc(")
    termination += method(library, "static void ClInternalConnectionTerminated(")
    termination += TERMINATION_SCENARIOS
    ffmpeg_source = (ROOT / "app/src/streaming/ffmpeg/FFmpegVideoDecoder.cpp").read_text()
    ffmpeg = FFMPEG + stripped_header(ROOT / "app/src/streaming/ffmpeg/IFFmpegVideoDecoder.hpp")
    ffmpeg += "\n#define private public\n"
    ffmpeg += stripped_header(ROOT / "app/src/streaming/ffmpeg/FFmpegVideoDecoder.hpp")
    ffmpeg += "\n#undef private\n"
    ffmpeg += method(ffmpeg_source, "int FFmpegVideoDecoder::submit_decode_unit(")
    ffmpeg += FFMPEG_SCENARIOS
    with tempfile.TemporaryDirectory(prefix="moonlight-lifecycle-") as directory:
        tmp = Path(directory)
        for name, code in (("session", harness), ("controllers", controllers),
                           ("termination", termination), ("ffmpeg", ffmpeg)):
            path = tmp / (name + ".cpp")
            path.write_text(code)
            for platform in ("switch1", "switch2"):
                binary = tmp / (name + platform)
                subprocess.run(
                    [cxx, "-std=c++20", "-Wall", "-Wextra", "-Werror",
                     "-Wno-unused-parameter", "-pthread",
                     "-D__SWITCH__", "-I" + str(ROOT / "app/src/streaming"),
                     *(["-D__SWITCH2__"] if platform == "switch2" else []),
                     str(path), "-o", str(binary)], check=True,
                )
                subprocess.run([str(binary)], check=True)
    print("Session sleep/lifetime, controller announcements, rumble ordering, termination threads, and FFmpeg recovery passed")


if __name__ == "__main__":
    main()
