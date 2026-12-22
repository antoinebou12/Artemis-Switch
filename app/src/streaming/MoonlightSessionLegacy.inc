#include "MoonlightSession.hpp"
#include "AVFrameHolder.hpp"
#include "FramePipelineTelemetry.hpp"
#include "GameStreamClient.hpp"
#include "InputManager.hpp"
#include "Settings.hpp"
#include "StreamDisconnectPolicy.hpp"
#include "StreamProfileStore.hpp"
#include "borealis.hpp"
#include "../features/host/CodecCapabilities.hpp"
#include <atomic>
#include <string.h>
#ifdef __SWITCH2__
#include "video/Vulkan/Switch2VulkanContext.hpp"
#include "Switch2VideoDecoder.hpp"
#include <switch.h>
#endif

#if defined(PLATFORM_IOS) || defined(PLATFORM_VISIONOS)
extern void getWindowSize(int* w, int* h);
#endif

using namespace brls;

int m_video_format;
// Atomic so decoder/audio/connection worker threads never observe a torn or
// half-written pointer while the UI thread tears the session down. The object
// may still be destroyed after clear(), so callbacks must not dereference only
// on this null-check alone; see ActiveSessionGuard for the full pinning model.
static std::atomic<MoonlightSession*> m_active_session = nullptr;
static std::atomic<uint64_t> m_session_generation{0};
static MoonlightSessionDecoderAndRenderProvider* m_provider = nullptr;

static MoonlightSession* active_session_ptr() noexcept {
    return m_active_session.load(std::memory_order_acquire);
}

MoonlightSession* MoonlightSession::activeSession() {
    return active_session_ptr();
}

void MoonlightSession::requestRestart() {
    // Read only the token on the decoder thread. The session itself belongs
    // to the main thread and may be gone by the time this task is processed.
    const uint64_t generation = m_session_generation.load();
    brls::sync([generation] {
        auto* session = active_session_ptr();
        if (session && session->m_generation == generation)
            session->restart();
    });
}

void MoonlightSession::set_provider(
    MoonlightSessionDecoderAndRenderProvider* provider) {
    m_provider = provider;
}

MoonlightSession::MoonlightSession(const std::string& address, int app_id,
                                   std::string appUuid) {
    m_address = address;
    m_app_id = app_id;
    m_app_uuid = std::move(appUuid);
    m_input_only = m_app_uuid == ApolloRemoteInputUuid;
    m_apollo_launch_options.appUuid = m_app_uuid;
    m_active_session.store(this, std::memory_order_release);
    m_generation = ++m_session_generation;

    m_video_decoder = m_provider->video_decoder();
    m_video_renderer = m_provider->video_renderer();
    m_audio_renderer = m_provider->audio_renderer();
}

MoonlightSession::~MoonlightSession() {
    if (m_video_decoder) {
        delete m_video_decoder;
    }

    if (m_video_renderer) {
        delete m_video_renderer;
    }

    if (m_audio_renderer) {
        delete m_audio_renderer;
    }

#ifdef __SWITCH2__
    if (auto* context = Switch2VulkanContext::current())
        context->setDockedHighRefresh(false);
#endif
    MoonlightSession* self = this;
    m_active_session.compare_exchange_strong(self, nullptr,
                                             std::memory_order_acq_rel);
}

// MARK: Connection callbacks

using artemis::streaming::StreamFailure;

static_assert(artemis::streaming::kGracefulTermination == ML_ERROR_GRACEFUL_TERMINATION &&
              artemis::streaming::kNoVideoTraffic == ML_ERROR_NO_VIDEO_TRAFFIC &&
              artemis::streaming::kNoVideoFrame == ML_ERROR_NO_VIDEO_FRAME &&
              artemis::streaming::kUnexpectedEarlyTermination ==
                  ML_ERROR_UNEXPECTED_EARLY_TERMINATION &&
              artemis::streaming::kProtectedContent == ML_ERROR_PROTECTED_CONTENT &&
              artemis::streaming::kFrameConversion == ML_ERROR_FRAME_CONVERSION);
static_assert(artemis::streaming::kStageAddress == STAGE_NAME_RESOLUTION &&
              artemis::streaming::kStageAudioInit == STAGE_AUDIO_STREAM_INIT &&
              artemis::streaming::kStageSetup == STAGE_RTSP_HANDSHAKE &&
              artemis::streaming::kStageControlInit == STAGE_CONTROL_STREAM_INIT &&
              artemis::streaming::kStageVideoInit == STAGE_VIDEO_STREAM_INIT &&
              artemis::streaming::kStageInputInit == STAGE_INPUT_STREAM_INIT &&
              artemis::streaming::kStageControlStart == STAGE_CONTROL_STREAM_START &&
              artemis::streaming::kStageVideoStart == STAGE_VIDEO_STREAM_START &&
              artemis::streaming::kStageAudioStart == STAGE_AUDIO_STREAM_START &&
              artemis::streaming::kStageInputStart == STAGE_INPUT_STREAM_START);

static std::string failure_message(StreamFailure failure) {
    switch (failure) {
    case StreamFailure::None:
        return "";
    case StreamFailure::NoVideo:
        return "error/no_video"_i18n;
    case StreamFailure::NoVideoFrame:
        return "error/no_video_frame"_i18n;
    case StreamFailure::EarlyTermination:
        return "error/early_termination"_i18n;
    case StreamFailure::ProtectedContent:
        return "error/protected_content"_i18n;
    case StreamFailure::FrameConversion:
        return "error/frame_conversion"_i18n;
    case StreamFailure::ConnectionLost:
        return "error/connection_lost"_i18n;
    case StreamFailure::Address:
        return "error/stage_address"_i18n;
    case StreamFailure::Setup:
        return "error/stage_rtsp"_i18n;
    case StreamFailure::Control:
        return "error/stage_control"_i18n;
    case StreamFailure::Media:
        return "error/stage_media"_i18n;
    case StreamFailure::Start:
        break;
    }
    return "error/stream_start"_i18n;
}

std::string MoonlightSession::termination_message() const {
    return failure_message(
        artemis::streaming::failureFromTermination(m_termination_error));
}

void MoonlightSession::connection_stage_starting(int stage) {
    brls::Logger::info("MoonlightSession: Starting: {}", LiGetStageName(stage));
}

void MoonlightSession::connection_stage_complete(int stage) {
    brls::Logger::info("MoonlightSession: Complete: {}", LiGetStageName(stage));
}

void MoonlightSession::connection_stage_failed(int stage, int error_code) {
    brls::Logger::error("MoonlightSession: Failed: {} with error code: {}",
                        LiGetStageName(stage), error_code);
    if (auto* session = active_session_ptr())
        session->m_failed_stage = stage;
}

void MoonlightSession::connection_started() {
    brls::Logger::info("MoonlightSession: Connection started");
    if (!active_session_ptr())
        return;

    MoonlightInputManager::instance().resetControllerState();
    // start() already cleared the stop flag. A stop that raced this callback
    // must win, so don't bring the session back.
    if (active_session_ptr()->m_stop_requested)
        return;
    active_session_ptr()->m_is_active = true;
    active_session_ptr()->m_restart_in_progress = false;
}

void MoonlightSession::connection_terminated(int error_code) {
    brls::Logger::info("MoonlightSession: Connection terminated with code: {}", error_code);

    // This runs on moonlight-common-c's termination thread. libnx cannot
    // detach threads, so on Switch the library joins this thread instead
    // (#328), and calling LiStopConnection() from here would deadlock waiting
    // for the thread that is waiting for us. It would also race deko3d and
    // orange-screen the console. Hand the work to the main thread.
    const uint64_t generation = m_session_generation.load();
    brls::sync([generation, error_code] {
        auto* session = active_session_ptr();
        if (session && session->m_generation == generation)
            session->handle_connection_terminated(error_code);
    });
}

void MoonlightSession::handle_connection_terminated(int error_code) {
    const auto action = artemis::streaming::connectionTerminatedAction(
        m_stop_requested, m_restart_in_progress.load(), error_code);

    m_is_active = false;
    if (action != artemis::streaming::ConnectionTerminatedAction::MarkTerminated)
        return;

    // Let the UI say why instead of closing silently.
    if (!m_stop_requested)
        m_termination_error = error_code;
    m_is_terminated = true;
}

void MoonlightSession::connection_log_message(const char* format, ...) {
    va_list arglist;
    va_start(arglist, format);
    va_list copy;
    va_copy(copy, arglist);
    const int size = vsnprintf(NULL, 0, format, copy);
    va_end(copy);

    std::string message(size > 0 ? size : 0, ' ');
    if (size > 0)
        vsnprintf(message.data(), message.size() + 1, format, arglist);
    va_end(arglist);

    while (!message.empty() && (message.back() == '\n' || message.back() == '\r'))
        message.pop_back();

    // Pass the text as an argument: library messages may contain { or }.
    brls::Logger::info("{}", message);
}

void MoonlightSession::connection_rumble(unsigned short controller,
                                         unsigned short lowFreqMotor,
                                         unsigned short highFreqMotor) {
    MoonlightInputManager::instance().handleRumble(controller, lowFreqMotor,
                                                   highFreqMotor);
}


void MoonlightSession::connection_rumble_triggers(uint16_t controllerNumber, 
                                                  uint16_t leftTriggerMotor, 
                                                  uint16_t rightTriggerMotor) 
{
    MoonlightInputManager::instance().handleRumbleTriggers(controllerNumber, leftTriggerMotor, rightTriggerMotor);
}

void MoonlightSession::connection_status_update(int connection_status) {
    if (active_session_ptr()) {
        active_session_ptr()->m_connection_status_is_poor =
            connection_status == CONN_STATUS_POOR;
    }
}

void MoonlightSession::connection_set_hdr_mode(bool use_hdr) {
    if (active_session_ptr()) {
        active_session_ptr()->m_use_hdr = use_hdr;
    }
}

// MARK: Video decoder callbacks

int MoonlightSession::video_decoder_setup(int video_format, int width,
                                          int height, int redraw_rate,
                                          void* context, int dr_flags) {
    m_video_format = video_format;
    if (auto* session = active_session_ptr()) {
        session->m_stream_format = video_format;
        session->m_stream_height = height;
        session->m_stream_fps = redraw_rate;
    }
    if (active_session_ptr() && !active_session_ptr()->m_input_only &&
        active_session_ptr()->m_video_decoder) {
        return active_session_ptr()->m_video_decoder->setup(
            video_format, width, height, redraw_rate, context, dr_flags);
    }
    return DR_OK;
}

void MoonlightSession::video_decoder_start() {
    if (active_session_ptr() && active_session_ptr()->m_video_decoder) {
        active_session_ptr()->m_video_decoder->start();
    }
}

void MoonlightSession::video_decoder_stop() {
    if (active_session_ptr() && active_session_ptr()->m_video_decoder) {
        active_session_ptr()->m_video_decoder->stop();
    }
}

void MoonlightSession::video_decoder_cleanup() {
    if (active_session_ptr() && active_session_ptr()->m_video_decoder) {
        active_session_ptr()->m_video_decoder->cleanup();
    }
}

int MoonlightSession::video_decoder_submit_decode_unit(
    PDECODE_UNIT decode_unit) {
    const uint64_t now = LiGetMicroseconds();
    const auto age = std::chrono::microseconds(
        now > decode_unit->receiveTimeUs ? now - decode_unit->receiveTimeUs : 0);
    AVFrameHolder::instance().recordArrival(
        int64_t(decode_unit->presentationTimeUs) * 1000,
        std::chrono::steady_clock::now() - age);

    if (active_session_ptr() && active_session_ptr()->m_video_decoder) {
        return active_session_ptr()->m_video_decoder->submit_decode_unit(
            decode_unit);
    }
    return DR_OK;
}

// MARK: Audio callbacks

int MoonlightSession::audio_renderer_init(
    int audio_configuration, const POPUS_MULTISTREAM_CONFIGURATION opus_config,
    void* context, int ar_flags) {
    if (active_session_ptr() && !active_session_ptr()->m_input_only &&
        active_session_ptr()->m_audio_renderer) {
        return active_session_ptr()->m_audio_renderer->init(
            audio_configuration, opus_config, context, ar_flags);
    }
    return DR_OK;
}

void MoonlightSession::audio_renderer_start() {
    if (active_session_ptr() && active_session_ptr()->m_audio_renderer) {
        active_session_ptr()->m_audio_renderer->start();
    }
}

void MoonlightSession::audio_renderer_stop() {
    if (active_session_ptr() && active_session_ptr()->m_audio_renderer) {
        active_session_ptr()->m_audio_renderer->stop();
    }
}

void MoonlightSession::audio_renderer_cleanup() {
    if (active_session_ptr() && active_session_ptr()->m_audio_renderer) {
        active_session_ptr()->m_audio_renderer->cleanup();
    }
}

void MoonlightSession::audio_renderer_decode_and_play_sample(
    char* sample_data, int sample_length) {
    if (active_session_ptr() && active_session_ptr()->m_audio_renderer) {
        active_session_ptr()->m_audio_renderer->decode_and_play_sample(
            sample_data, sample_length);
    }
}

// MARK: MoonlightSession

static void stream_size(int& w, int& h) {
    const auto custom = artemis::streaming::StreamProfileStore::instance().get();
    if (custom.customResolutionEnabled) {
        w = custom.width;
        h = custom.height;
        brls::Logger::info("Artemis custom stream resolution: {}x{}", w, h);
    } else {
        const int resolution = Settings::instance().resolution();
        h = resolution;
        w = artemis::streaming::streamWidthFromHeight(
            h, Settings::instance().aspect_ratio());
        if (resolution == -1) {
#ifdef __SWITCH2__
            u32 nativeWidth = Application::windowWidth, nativeHeight = Application::windowHeight;
            nwindowGetDimensions(nwindowGetDefault(), &nativeWidth, &nativeHeight);
            w = nativeWidth;
            h = nativeHeight;
#elif defined(PLATFORM_IOS) || defined(PLATFORM_VISIONOS)
            getWindowSize(&w, &h);
#else
            h = Application::windowHeight;
            w = Application::windowWidth;
#endif

            const int nativeResolutionScale = Settings::instance().native_resolution_scale();
            if (nativeResolutionScale != 100 && w > 0 && h > 0) {
                w = (w * nativeResolutionScale + 50) / 100;
                h = (h * nativeResolutionScale + 50) / 100;
            }
        }
    }

    // Video dimensions must be even for the decoder and common YUV formats.
    if ((h & 1) == 1)
        h += 1;
    if ((w & 1) == 1)
        w += 1;
}

void MoonlightSession::start(ServerCallback<bool> callback, bool is_sunshine) {
    m_is_sunshine = is_sunshine;
    m_stop_requested = false;
    m_is_terminated = false;
    m_termination_error = 0;
    m_failed_stage = STAGE_NONE;
    m_display_size_changed_ms = 0;

    LiInitializeStreamConfiguration(&m_config);

    stream_size(m_config.width, m_config.height);
    m_config.fps = Settings::instance().fps();
    if (m_apollo_launch_options.virtualDisplay &&
        m_apollo_launch_options.width > 0 &&
        m_apollo_launch_options.height > 0) {
        m_config.width = m_apollo_launch_options.width;
        m_config.height = m_apollo_launch_options.height;
        if (m_apollo_launch_options.refreshRate > 0)
            m_config.fps = m_apollo_launch_options.refreshRate;
    }
#ifdef __SWITCH2__
    if (auto* context = Switch2VulkanContext::current())
        context->setDockedHighRefresh(m_config.fps >= 120 && m_config.height <= 1440);
    m_config.colorSpace = COLORSPACE_REC_709;
    m_config.colorRange = COLOR_RANGE_LIMITED;
#endif
    m_config.clientRefreshRateX100 =
        artemis::stream::resolveClientRefreshRateX100(
            m_config.fps, Settings::instance().client_refresh_rate_x100());
    m_config.audioConfiguration =
        Settings::instance().stream_audio_configuration() ==
                STREAM_AUDIO_51_SURROUND
            ? AUDIO_CONFIGURATION_51_SURROUND
            : AUDIO_CONFIGURATION_STEREO;
    {
        const auto advanced =
            artemis::stream::AdvancedStreamOptionsStore::instance().get();
        m_config.packetSize =
            artemis::stream::resolveStreamPacketSize(advanced);
    }
    m_config.streamingRemotely = STREAM_CFG_AUTO;
    m_config.bitrate = Settings::instance().bitrate();
    static_assert(artemis::stream::kEncryptNone == ENCFLG_NONE &&
                  artemis::stream::kEncryptAudio == ENCFLG_AUDIO &&
                  artemis::stream::kEncryptVideo == ENCFLG_VIDEO &&
                  artemis::stream::kEncryptAll == static_cast<int>(ENCFLG_ALL));
    m_config.encryptionFlags = artemis::stream::streamEncryptionFlags(
        m_is_sunshine, Settings::instance().encrypt_video());

    switch (Settings::instance().video_codec()) {
    case H264:
        m_config.supportedVideoFormats = artemis::stream::supportedVideoFormats(
            artemis::stream::StreamVideoCodec::H264,
            Settings::instance().request_hdr());
        break;
    case H265:
        m_config.supportedVideoFormats = artemis::stream::supportedVideoFormats(
            artemis::stream::StreamVideoCodec::H265,
            Settings::instance().request_hdr());
        break;
    case AV1:
        m_config.supportedVideoFormats = artemis::stream::supportedVideoFormats(
            artemis::stream::StreamVideoCodec::AV1,
            Settings::instance().request_hdr());
        break;
    default:
        break;
    }

#ifdef __SWITCH2__
    m_config.supportedVideoFormats &=
        Switch2VideoDecoder::hardwareFormats() | Switch2VideoDecoder::softwareFormats();
    if (!m_config.supportedVideoFormats) {
        brls::Logger::warning("No decoder for the selected codec, using H.264");
        m_config.supportedVideoFormats = VIDEO_FORMAT_H264;
    }
#endif

    LiInitializeConnectionCallbacks(&m_connection_callbacks);
    m_connection_callbacks.stageStarting = connection_stage_starting;
    m_connection_callbacks.stageComplete = connection_stage_complete;
    m_connection_callbacks.stageFailed = connection_stage_failed;
    m_connection_callbacks.connectionStarted = connection_started;
    m_connection_callbacks.connectionTerminated = connection_terminated;
    m_connection_callbacks.logMessage = connection_log_message;
    m_connection_callbacks.rumble = connection_rumble;
    m_connection_callbacks.rumbleTriggers = connection_rumble_triggers;
    m_connection_callbacks.connectionStatusUpdate = connection_status_update;
#ifdef __SWITCH__
    m_connection_callbacks.setMotionEventState = MoonlightInputManager::setConsoleMotionRate;
#endif
    m_connection_callbacks.setHdrMode = connection_set_hdr_mode;

    LiInitializeVideoCallbacks(&m_video_callbacks);
    m_video_callbacks.setup = video_decoder_setup;
    m_video_callbacks.start = video_decoder_start;
    m_video_callbacks.stop = video_decoder_stop;
    m_video_callbacks.cleanup = video_decoder_cleanup;
    m_video_callbacks.submitDecodeUnit = video_decoder_submit_decode_unit;

    if (m_video_decoder)
        m_video_callbacks.capabilities = m_video_decoder->capabilities();

    LiInitializeAudioCallbacks(&m_audio_callbacks);
    m_audio_callbacks.init = audio_renderer_init;
    m_audio_callbacks.start = audio_renderer_start;
    m_audio_callbacks.stop = audio_renderer_stop;
    m_audio_callbacks.cleanup = audio_renderer_cleanup;
    m_audio_callbacks.decodeAndPlaySample = audio_renderer_decode_and_play_sample;

    if (m_audio_renderer)
        m_audio_callbacks.capabilities = m_audio_renderer->capabilities();

    GameStreamClient::instance().start(
        m_address, m_config, m_app_id, [this, callback](auto result) {
            if (result.isSuccess()) {
                m_config = result.value();
                brls::async([this, callback, generation = m_generation]() mutable {
                    auto m_data = GameStreamClient::instance().server_data(m_address);

                    // Advisory: if the host does not advertise the requested
                    // codec profile, warn without blocking the stream. The manual
                    // codec choice remains authoritative.
                    const auto codecs = artemis::host::decodeServerCodecMask(
                        m_data.serverInfo.serverCodecModeSupport);
                    const artemis::host::CodecKind chosen =
                        Settings::instance().video_codec() == H264
                            ? artemis::host::CodecKind::H264
                            : (Settings::instance().video_codec() == AV1
                                   ? artemis::host::CodecKind::AV1
                                   : artemis::host::CodecKind::H265);
                    if (!artemis::host::supportsCodec(
                            codecs, chosen, Settings::instance().request_hdr())) {
                        brls::Logger::warning(
                            "MoonlightSession: host does not advertise the "
                            "requested codec (mask 0x{:X}); falling back to the "
                            "host's negotiated format",
                            m_data.serverInfo.serverCodecModeSupport);
                    }

                    int result = LiStartConnection(
                        &m_data.serverInfo, &m_config, &m_connection_callbacks,
                        &m_video_callbacks, &m_audio_callbacks, NULL, 0, NULL, 0);

                    brls::sync([callback, result, generation] {
                        if (result != 0) {
                            // Do not LiStopConnection here: this can still race
                            // the in-flight deko3d present. Mark dead and let
                            // StreamingView::terminate() stop on the next frame.
                            int failed_stage = STAGE_NONE;
                            auto* session = active_session_ptr();
                            if (session && session->m_generation == generation) {
                                failed_stage = session->m_failed_stage;
                                session->m_is_active = false;
                                session->m_is_terminated = true;
                            }
                            // Only a video failure can be the AV1 decoder.
                            if (Settings::instance().video_codec() == AV1 &&
                                (failed_stage == STAGE_VIDEO_STREAM_INIT ||
                                 failed_stage == STAGE_VIDEO_STREAM_START)) {
                                callback(GSResult<bool>::failure(
                                    "error/av1_decoder_unavailable"_i18n));
                            } else {
                                callback(GSResult<bool>::failure(failure_message(
                                    artemis::streaming::failureFromStage(failed_stage))));
                            }
                        } else {
                            callback(GSResult<bool>::success(true));
                        }
                    });
                });
            } else {
                brls::Logger::error(
                    "MoonlightSession: Failed to start stream: {}",
                    result.error().c_str());
                callback(GSResult<bool>::failure(result.error()));
            }
        }, m_apollo_launch_options);
}

void MoonlightSession::stop(int terminate_app, bool sync_host_quit) {
    if (m_stop_requested.exchange(true))
        return;

    m_restart_requested = false;
    m_restart_in_progress = false;
    m_is_active = false;

    // Sunshine can leave the host session paused after LiStopConnection alone
    // (community report: Moonlight-Switch #215). Always cancel for Sunshine so
    // other clients can reconnect without restarting the host service.
    if (terminate_app) {
        if (sync_host_quit)
            GameStreamClient::instance().quitNow(m_address);
        else
            GameStreamClient::instance().quit(m_address, [](auto _) {});
    }

    if (!m_suspended && m_video_renderer)
        m_video_renderer->invalidateHardwareResources();
    LiStopConnection();

    // LiStopConnection() joins the workers and then runs the decoder and audio
    // cleanup callbacks, which find this session through the active pointer.
    // Clearing it any earlier would skip them and leak the audio driver and
    // the decoder of every stream.
    MoonlightSession* self = this;
    m_active_session.compare_exchange_strong(self, nullptr,
                                             std::memory_order_acq_rel);
}

void MoonlightSession::stopForApplicationExit() {
    stop(/*terminate_app=*/1, /*sync_host_quit=*/true);
}

void MoonlightSession::restart() {
    // Queued from the decoder thread with brls::sync; the user may have
    // stopped the stream before it ran. Don't bring it back.
    if (m_stop_requested || m_is_terminated)
        return;

    // The UI owns HID and the GPU, so processPendingRestart() stops the old
    // transport from the next visible frame.
    m_restart_requested.store(true);
}

void MoonlightSession::processPendingRestart() {
    // Leave decoder/GPU teardown until the render thread is back in focus.
    if (m_suspended || !m_is_active.load() ||
        !m_restart_requested.exchange(false))
        return;
    // The generation restartWithApolloOptions() gives the new connection.
    const uint64_t generation = m_session_generation.load() + 1;
    restartWithApolloOptions(m_apollo_launch_options, [generation](const GSResult<bool>& result) {
        if (result.isSuccess()) {
            brls::Logger::info("MoonlightSession: Reconnected");
        } else {
            brls::Logger::info("MoonlightSession: Reconnection failed");
            auto* session = active_session_ptr();
            if (session && session->m_generation == generation) {
                session->m_termination_error = artemis::streaming::kReconnectFailed;
                session->m_is_active = false;
                session->m_is_terminated = true;
            }
        }
    });
}

void MoonlightSession::restartWithApolloOptions(
    APOLLO_LAUNCH_OPTIONS options, ServerCallback<bool> callback) {
    m_is_active.store(false);
    m_is_terminated.store(false);
    m_restart_in_progress.store(true);
    // The renderer samples decoder memory that LiStopConnection() frees.
    if (m_video_renderer)
        m_video_renderer->invalidateHardwareResources();
    m_invalidate_renderer_pending = false;
    LiStopConnection();
    // Callbacks still queued for the old connection no longer apply.
    m_generation = ++m_session_generation;
    // Old control/decoder callbacks have stopped. Clear their motion requests
    // and announce all connected pads again to the new transport.
    m_restart_requested.store(false);
    MoonlightInputManager::instance().resetForNewSession();
    m_apollo_launch_options = std::move(options);

    start([callback, generation = m_generation](const GSResult<bool>& result) {
        auto* session = active_session_ptr();
        if (session && session->m_generation == generation)
            session->m_restart_in_progress = false;
        callback(result);
    }, m_is_sunshine);
}

void MoonlightSession::follow_display_size() {
    // With the Native resolution the stream follows the display, so docking
    // or undocking reconnects at the new size once it has settled.
    // A custom resolution or a virtual display size was picked on purpose.
    if (Settings::instance().resolution() != -1 || m_input_only ||
        artemis::streaming::StreamProfileStore::instance()
            .get()
            .customResolutionEnabled ||
        (m_apollo_launch_options.virtualDisplay &&
         m_apollo_launch_options.width > 0 &&
         m_apollo_launch_options.height > 0))
        return;

    int width, height;
    stream_size(width, height);
    if (width == m_config.width && height == m_config.height) {
        m_display_size_changed_ms = 0;
        return;
    }

    const uint64_t now = LiGetMillis();
    if (m_display_size_changed_ms == 0)
        m_display_size_changed_ms = now;
    if (now - m_display_size_changed_ms < 1000)
        return;

    brls::Logger::info("MoonlightSession: display changed from {}x{} to {}x{}, reconnecting",
                       m_config.width, m_config.height, width, height);
    restart();
}

void MoonlightSession::set_suspended(bool suspended) {
    if (m_suspended == suspended)
        return;

    m_suspended = suspended;
    brls::Logger::info("MoonlightSession: rendering {}",
                       suspended ? "suspended" : "resumed");

    // The renderer belongs to the decoder callbacks, so let draw() reset it
    // on the render thread instead of reaching for it from here.
    if (!suspended)
        m_invalidate_renderer_pending = true;
}

void MoonlightSession::draw(NVGcontext* vg, int width, int height) {
    // Off screen nothing we draw is shown, and during a sleep the graphics
    // service may be going away underneath us.
    if (m_suspended)
        return;

    if (!artemis::streaming::shouldPresentStreamFrame(m_is_terminated.load(),
                                                      m_is_active.load()))
        return;

#ifdef PLATFORM_SWITCH
    follow_display_size();
#endif

    if (!m_input_only && m_video_decoder && m_video_renderer) {
        if (m_invalidate_renderer_pending) {
            m_invalidate_renderer_pending = false;
            m_video_renderer->invalidateHardwareResources();
        }

        bool consumed = false;
        AVFrameHolder::instance().get(
            [this, vg, width, height](AVFrame* frame) {
                m_video_renderer->draw(vg, width, height, frame, m_video_format);
            }, &consumed);
#ifdef __SWITCH2__
        if (auto* context = Switch2VulkanContext::current())
            context->videoFrameChanged(consumed);
#endif

        const auto pipe =
            artemis::streaming::FramePipelineTelemetry::instance().snapshot();
        AVFrameHolder::instance().updatePresentCostMs(
            pipe.renderMsP95, pipe.gpuSubmitMsP95, pipe.havePresentCostSamples);

        const uint64_t now = LiGetMillis();
        if (m_last_stats_update_ms == 0 || now - m_last_stats_update_ms >= 250) {
            m_session_stats.video_decode_stats = *m_video_decoder->video_decode_stats();
            m_session_stats.video_render_stats = *m_video_renderer->video_render_stats();
            m_last_stats_update_ms = now;
        }
    }
}
