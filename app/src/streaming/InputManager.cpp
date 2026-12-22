#ifdef __SWITCH__
#include <switch.h>
#include <borealis/platforms/switch/switch_input.hpp>
#endif

#include "InputManager.hpp"
#include "Limelight.h"
#include "Settings.hpp"
#include <borealis.hpp>
#include <streaming_view.hpp>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <limits>

#include "../features/input/SwitchMotionPolicy.hpp"
#include "../features/input/SwitchMotionPolicyStore.hpp"
#include "../features/input/ControllerTopology.hpp"
#include "../features/input/HostKeyboardShortcuts.hpp"
#include "../features/input/InputSettingsStore.hpp"
#include "../features/input/ControllerDiagnostics.hpp"
#include "../features/video/DisplayTransform.hpp"
#include "../features/video/DisplayTransformStore.hpp"
#include "../features/video/DisplayCoordinateMapper.hpp"

#ifdef __SWITCH__
#include "SwitchConsoleMotion.hpp"
#endif

namespace {

uint64_t steadyNowMs() {
    return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
                                     std::chrono::steady_clock::now().time_since_epoch())
                                     .count());
}
} // namespace

void MoonlightInputManager::setInputEnabled(bool enabled) {
    // Arm on both edges: a press can straddle the overlay opening or closing.
    if (inputEnabled != enabled) armHeldButtonGuards();
    inputEnabled = enabled;
#ifdef __SWITCH__
    if (!enabled) releaseConsoleMotion();
#endif
}

void MoonlightInputManager::armHeldButtonGuards() {
    for (auto& guard : heldButtonGuards)
        guard.arm();
}

#ifdef __SWITCH__
void MoonlightInputManager::setConsoleMotionRate(uint16_t slot, uint8_t type, uint16_t hz) {
    if (slot == 0 && (type == LI_MOTION_TYPE_ACCEL || type == LI_MOTION_TYPE_GYRO))
        consoleMotion.request(type == LI_MOTION_TYPE_GYRO ? 1 : 0, hz);
}
#endif

// Keep Moonlight-Switch's existing input implementation and intercept only the
// controller motion send boundary. This means mouse, keyboard, touch, rumble,
// button mapping, and controller state handling remain upstream-compatible.
static int ArtemisSendControllerMotionEvent(uint8_t controllerNumber,
                                            uint8_t motionType,
                                            float x, float y, float z) {
    const auto& options =
        artemis::input::SwitchMotionPolicyStore::instance().get();

#ifdef __SWITCH__
    // Borealis uses -2 only for handheld with an absent/placeholder native sample.
    if (controllerNumber == static_cast<uint8_t>(-2)) {
        consoleMotion.observeMissing(steadyNowMs());
        return 0;
    }
    // Every player reports motion now. Only player 1's own samples say that the
    // handheld sensor works; another pad must not cancel its fallback.
    if (controllerNumber == UINT8_MAX || controllerNumber == 0)
        consoleMotion.observeNative();
#endif
    const int slot = controllerNumber == UINT8_MAX ? 0 : controllerNumber;
    const uint64_t nowMs = steadyNowMs();
    artemis::input::ControllerDiagnostics::instance().recordMotion(
        slot, motionType == LI_MOTION_TYPE_GYRO, x, y, z, false, nowMs);
    if (!options.allowGamepadMotionSensors) return 0;
    return LiSendControllerMotionEvent(slot, motionType, x, y, z);
}

// All includes used by InputManagerLegacy.inc are already loaded above, so this
// macro only rewrites the actual motion-send calls in the original source body.
#define LiSendControllerMotionEvent ArtemisSendControllerMotionEvent
#include "InputManagerLegacy.inc"
#undef LiSendControllerMotionEvent
