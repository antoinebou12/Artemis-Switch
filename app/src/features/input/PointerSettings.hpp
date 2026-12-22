#pragma once

#include <cstddef>
#include <string_view>

namespace artemis::input {

enum class PointerMode {
    MultiTouch,
    Absolute,
    AbsoluteSwapped,
    TrackpadNatural,
    TrackpadGaming,
    Disabled,
};

struct NormalizedRegion {
    float left = 0.0f;
    float top = 0.0f;
    float right = 1.0f;
    float bottom = 1.0f;
};

struct PointerSettings {
    PointerMode mode = PointerMode::TrackpadNatural;
    bool localCursor = false;
    bool naturalScrolling = true;
    bool tapToClick = true;
    bool twoFingerRightClick = true;
    bool twoFingerScroll = true;
    float sensitivityX = 1.0f;
    float sensitivityY = 1.0f;
    float scrollSensitivity = 1.0f;
    float dragThreshold = 8.0f;
    NormalizedRegion region;
};

PointerSettings validatePointerSettings(PointerSettings settings);
PointerMode pointerModeFromLegacyTouchscreen(bool touchscreenMouseMode);
const char* pointerModeName(PointerMode mode);
bool pointerModeFromName(std::string_view name, PointerMode& mode);
bool isTrackpadMode(PointerMode mode);
bool isAbsoluteMode(PointerMode mode);
// Trackpad modes: with two-finger scrolling off, a multi-finger drag does
// nothing instead of moving the pointer.
bool panMovesPointer(const PointerSettings& settings, std::size_t fingers);

} // namespace artemis::input
