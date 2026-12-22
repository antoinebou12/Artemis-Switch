#include "StreamFailure.hpp"

#include <cassert>
#include <initializer_list>

using namespace artemis::streaming;

int main() {
    // The host or the user ended the stream: nothing to explain.
    assert(failureFromTermination(0) == StreamFailure::None);

    assert(failureFromTermination(-100) == StreamFailure::NoVideo);
    assert(failureFromTermination(-101) == StreamFailure::NoVideoFrame);
    assert(failureFromTermination(-102) == StreamFailure::EarlyTermination);
    assert(failureFromTermination(-103) == StreamFailure::ProtectedContent);
    assert(failureFromTermination(-104) == StreamFailure::FrameConversion);

    // Socket errors and a failed reconnect both mean the connection is gone.
    assert(failureFromTermination(110) == StreamFailure::ConnectionLost);
    assert(failureFromTermination(kReconnectFailed) == StreamFailure::ConnectionLost);

    assert(failureFromStage(kStageAddress) == StreamFailure::Address);
    assert(failureFromStage(kStageSetup) == StreamFailure::Setup);
    assert(failureFromStage(kStageControlInit) == StreamFailure::Control);
    assert(failureFromStage(kStageControlStart) == StreamFailure::Control);
    for (int stage : {kStageVideoInit, kStageVideoStart, kStageAudioInit, kStageAudioStart,
                      kStageInputInit, kStageInputStart})
        assert(failureFromStage(stage) == StreamFailure::Media);

    // No stage reported, or one this build does not know.
    assert(failureFromStage(0) == StreamFailure::Start);
    assert(failureFromStage(99) == StreamFailure::Start);

    return 0;
}
