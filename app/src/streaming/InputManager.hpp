//
//  InputManager.hpp
//  Moonlight
//
//  Created by Даниил Виноградов on 27.05.2021.
//

#pragma once

#include "Singleton.hpp"
#include "keyboard_view.hpp"
#include "../features/input/ControllerBattery.hpp"
#include "../features/input/HeldButtonGuard.hpp"
#include "../features/input/StickDeadzone.hpp"
#include "../features/input/ControllerSessionReset.hpp"
#include <borealis.hpp>
#include <atomic>
#include <chrono>
#include <mutex>
#include <optional>
#include <vector>

// Moonlight ready gamepad
struct GamepadState {
    short buttonFlags = 0;
    unsigned char leftTrigger = 0;
    unsigned char rightTrigger = 0;
    short leftStickX = 0;
    short leftStickY = 0;
    short rightStickX = 0;
    short rightStickY = 0;

    bool is_equal(GamepadState other) {
        return buttonFlags == other.buttonFlags &&
               leftTrigger == other.leftTrigger &&
               rightTrigger == other.rightTrigger &&
               leftStickX == other.leftStickX &&
               leftStickY == other.leftStickY &&
               rightStickX == other.rightStickX &&
               rightStickY == other.rightStickY;
    }
};

struct MouseStateS {
    float scroll_y = 0;
    bool l_pressed = 0;
    bool m_pressed = 0;
    bool r_pressed = 0;
};

// Keeps the buttons of a local combo, like the overlay one, away from the
// host. A lone combo button is held back for a moment in case the rest of the
// combo follows; once the whole combo is down, its buttons stay held back
// until they are let go.
class ComboHold {
  public:
    uint32_t update(uint32_t buttons, uint32_t combo,
                    std::chrono::steady_clock::time_point now);

  private:
    uint32_t forwarded = 0;
    uint32_t waiting = 0;
    uint32_t suppressed = 0;
    std::chrono::steady_clock::time_point since;
};

struct RumbleValues {
    unsigned short lowFreqMotor = 0;
    unsigned short highFreqMotor = 0;
    uint16_t leftTriggerMotor = 0;
    uint16_t rightTriggerMotor = 0;
};

class MoonlightInputManager : public Singleton<MoonlightInputManager> {
public:
    MoonlightInputManager();
    void dropInput();
    // Forgets everything the previous stream told the host, so a new session
    // re-announces its pads instead of assuming the host still knows them.
    void resetForNewSession();
    // Stops every motor. Safe to call when no stream is running.
    void stopAllRumble();
    // Re-announces every pad on the next input frame. Safe from any thread.
    void resetControllerState() { resetControllers = true; }
    void handleInput(bool ignoreTouch = false);
    // Sample pads into ControllerDiagnostics without requiring stream focus.
    void sampleDiagnostics();
    void sendMouseScroll(brls::Point scroll);
    void handleRumble(unsigned short controller, unsigned short lowFreqMotor, unsigned short highFreqMotor);
    void handleRumbleTriggers(unsigned short controller, unsigned short lowFreqMotor, unsigned short highFreqMotor);
    void updateTouchScreenPanDelta(brls::PanGestureStatus panStatus);
    void reloadButtonMappingLayout();
    void setInputEnabled(bool enabled);
#ifdef __SWITCH__
    static void setConsoleMotionRate(uint16_t slot, uint8_t type, uint16_t hz);
#endif
    void setRumbleEnabled(bool enabled);
    static void leftMouseClick();
    static void rightMouseClick();
    static bool sendKeyboardShortcut(const std::vector<short>& keys);
    static bool moveActiveWindowToDisplay(bool moveRight);

private:
    enum class DesktopScrollAxis {
        None,
        Horizontal,
        Vertical,
    };

    std::mutex rumbleMutex;
    RumbleValues rumbleCache[GAMEPADS_MAX];
    bool rumbleEnabled = true;
    GamepadState lastGamepadStates[GAMEPADS_MAX];
    artemis::input::BatteryReading lastBatteryReadings[GAMEPADS_MAX];
    uint64_t lastBatterySendMs[GAMEPADS_MAX] = {};
    ComboHold comboHolds[GAMEPADS_MAX][3];
    artemis::input::HeldButtonGuard heldButtonGuards[GAMEPADS_MAX];
    brls::ControllerButton mappingButtons[brls::_BUTTON_MAX];
    std::optional<brls::PanGestureStatus> panStatus;
    std::map<uint32_t, bool> activeTouchIDs;
    brls::Point desktopMouseRemainder = {0, 0};
    brls::Point desktopScrollRemainder = {0, 0};
    brls::Point scrollLogInput = {0, 0};
    int64_t scrollLogSentX = 0;
    int64_t scrollLogSentY = 0;
    unsigned scrollLogEvents = 0;
    float loggedScrollSensitivity = -1;
    std::chrono::steady_clock::time_point lastScrollLog = {};
    float pendingHorizontalScroll = 0;
    unsigned pendingHorizontalScrollEvents = 0;
    DesktopScrollAxis desktopScrollAxis = DesktopScrollAxis::None;
    std::chrono::steady_clock::time_point lastDesktopScrollEvent;
    bool inputDropped = false;
    bool inputEnabled = true;
    // Mouse and scroll pacing state. These were function-level statics, which
    // meant they outlived the stream that produced them and leaked into the
    // next session.
    MouseStateS lastMouseState = {};
    std::chrono::high_resolution_clock::time_point lastScrollSentAt =
        std::chrono::high_resolution_clock::now();
    std::atomic<bool> resetControllers = true;
    short announcedControllers = 0;

    brls::ControllerState mapController(brls::ControllerState controller);
    static short glfwKeyToVKKey(brls::BrlsKeyboardScancode key);
    void sendRelativeMouseMove(brls::Point offset);
    void handleControllerBattery(int slot, uint64_t nowMs);
    void forgetBattery(int slot);
    void handleDesktopMouseScroll(brls::Point scroll);

    GamepadState getControllerState(int controllerNum, bool specialKey);
    void holdBackLocalCombos(int controllerNum, brls::ControllerState& controller);
    void armHeldButtonGuards();
    void handleControllers(bool specialKey);

    static short connectedControllers();
};
