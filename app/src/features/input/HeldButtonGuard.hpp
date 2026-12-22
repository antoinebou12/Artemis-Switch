#pragma once

#include <cstddef>
#include <cstdint>

namespace artemis::input {

// Keeps buttons that were already down when the stream (re)gained input away
// from the host until they are let go.
//
// Closing the overlay with A, or still holding part of the combo that opened
// it, would otherwise reach the game as a fresh press. Idea from
// Moonlight-Switch PR #392 by Azkali.
class HeldButtonGuard {
public:
    // Treat every button as held. The next filter() call clears the ones that
    // are actually up, so idle buttons work on their first press.
    void arm() {
        held_ = ~0U;
    }

    // Clears held buttons in place. Returns true if any press was withheld.
    template <typename Buttons>
    bool filter(Buttons& buttons, std::size_t count) {
        bool withheld = false;
        for (std::size_t i = 0; i < count && i < 32; ++i) {
            const uint32_t bit = 1U << i;
            if (!buttons[i]) {
                held_ &= ~bit;
            } else if (held_ & bit) {
                buttons[i] = false;
                withheld = true;
            }
        }
        return withheld;
    }

    [[nodiscard]] bool isHeld(std::size_t button) const {
        return button < 32 && (held_ & (1U << button)) != 0;
    }

private:
    uint32_t held_ = 0;
};

} // namespace artemis::input
