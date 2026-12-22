#pragma once

namespace artemis::streaming {

// Why a stream failed to start or ended, for the message shown to the user.
enum class StreamFailure {
    None,
    NoVideo,
    NoVideoFrame,
    EarlyTermination,
    ProtectedContent,
    FrameConversion,
    ConnectionLost,
    Address,
    Setup,
    Control,
    Media,
    Start,
};

// Limelight.h values, checked where the session uses them.
constexpr int kGracefulTermination = 0;
constexpr int kNoVideoTraffic = -100;
constexpr int kNoVideoFrame = -101;
constexpr int kUnexpectedEarlyTermination = -102;
constexpr int kProtectedContent = -103;
constexpr int kFrameConversion = -104;
// Not from Limelight: an automatic reconnect did not succeed.
constexpr int kReconnectFailed = -1;

constexpr int kStageAddress = 2;
constexpr int kStageAudioInit = 3;
constexpr int kStageSetup = 4;
constexpr int kStageControlInit = 5;
constexpr int kStageVideoInit = 6;
constexpr int kStageInputInit = 7;
constexpr int kStageControlStart = 8;
constexpr int kStageVideoStart = 9;
constexpr int kStageAudioStart = 10;
constexpr int kStageInputStart = 11;

// None when the host or the user ended the stream normally.
constexpr StreamFailure failureFromTermination(int errorCode) {
    switch (errorCode) {
        case kGracefulTermination:
            return StreamFailure::None;
        case kNoVideoTraffic:
            return StreamFailure::NoVideo;
        case kNoVideoFrame:
            return StreamFailure::NoVideoFrame;
        case kUnexpectedEarlyTermination:
            return StreamFailure::EarlyTermination;
        case kProtectedContent:
            return StreamFailure::ProtectedContent;
        case kFrameConversion:
            return StreamFailure::FrameConversion;
        default:
            return StreamFailure::ConnectionLost;
    }
}

constexpr StreamFailure failureFromStage(int stage) {
    switch (stage) {
        case kStageAddress:
            return StreamFailure::Address;
        case kStageSetup:
            return StreamFailure::Setup;
        case kStageControlInit:
        case kStageControlStart:
            return StreamFailure::Control;
        case kStageVideoInit:
        case kStageVideoStart:
        case kStageAudioInit:
        case kStageAudioStart:
        case kStageInputInit:
        case kStageInputStart:
            return StreamFailure::Media;
        default:
            return StreamFailure::Start;
    }
}

} // namespace artemis::streaming
