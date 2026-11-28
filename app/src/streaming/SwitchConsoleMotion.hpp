#pragma once

#include "../features/input/ConsoleMotion.hpp"
#include <switch.h>

namespace {

struct ConsoleHid {
    bool initialize() { return R_SUCCEEDED(hidInitializeSevenSixAxisSensor()); }
    bool begin() { return R_SUCCEEDED(hidStartSevenSixAxisSensor()); }
    void end() { hidStopSevenSixAxisSensor(); }
    bool finalize() { return R_SUCCEEDED(hidFinalizeSevenSixAxisSensor()); }

    bool read(artemis::input::ConsoleSample& sample) {
        HidSevenSixAxisSensorState state{};
        size_t count = 0;
        if (R_FAILED(hidGetSevenSixAxisSensorStates(&state, 1, &count)) || count != 1)
            return false;
        sample.timestamp = state.timestamp0;
        sample.number = state.sampling_number;
        std::copy_n(state.unk_x18, 10, sample.raw);
        return true;
    }
};

ConsoleHid consoleHid;
artemis::input::ConsoleMotionRouter<ConsoleHid> consoleMotion(consoleHid);

void releaseConsoleMotion() { consoleMotion.release(); }
void resetConsoleMotionForHost() { consoleMotion.resetHost(); }

void pollConsoleMotion(uint64_t now) {
    const auto& options = artemis::input::SwitchMotionPolicyStore::instance().get();
    const bool enabled = options.allowGamepadMotionSensors && options.allowConsoleMotionFallback &&
                         appletGetOperationMode() == AppletOperationMode_Handheld;
    consoleMotion.poll(now, enabled, [now](unsigned index, const float* v) {
        artemis::input::ControllerDiagnostics::instance().recordMotion(
            0, index != 0, v[0], v[1], v[2], true, now);
        LiSendControllerMotionEvent(0, index ? LI_MOTION_TYPE_GYRO : LI_MOTION_TYPE_ACCEL,
                                    v[0], v[1], v[2]);
    });
}
} // namespace
