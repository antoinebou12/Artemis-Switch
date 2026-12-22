#include "HeldButtonGuard.hpp"

#include <array>
#include <cassert>

using artemis::input::HeldButtonGuard;

int main() {
    constexpr std::size_t A = 0, B = 1, Count = 21;
    using Buttons = std::array<bool, Count>;

    // Never armed: everything passes through.
    {
        HeldButtonGuard guard;
        Buttons buttons{};
        buttons[A] = true;
        assert(!guard.filter(buttons, Count));
        assert(buttons[A]);
    }

    // A closed the overlay and is still down: withheld until released, while a
    // button that was up works on its first press.
    {
        HeldButtonGuard guard;
        guard.arm();

        Buttons frame{};
        frame[A] = true;
        assert(guard.filter(frame, Count));
        assert(!frame[A]);
        assert(guard.isHeld(A));
        assert(!guard.isHeld(B));

        frame = {};
        frame[A] = true;
        frame[B] = true;
        assert(guard.filter(frame, Count));
        assert(!frame[A] && frame[B]);

        frame = {};
        assert(!guard.filter(frame, Count));
        assert(!guard.isHeld(A));

        frame[A] = true;
        assert(!guard.filter(frame, Count));
        assert(frame[A]);
    }
    return 0;
}
