/**
Copyright (C) 2026  Matthew Kosarek

This program is free software: you can redistribute it and/or modify
it under the terms of the GNU General Public License as published by
the Free Software Foundation, either version 3 of the License, or
(at your option) any later version.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with this program.  If not, see <http://www.gnu.org/licenses/>.
**/

#ifndef MIRACLEWM_SHUTDOWN_REQUEST_H
#define MIRACLEWM_SHUTDOWN_REQUEST_H

#include <atomic>

namespace miracle
{

/// The exit code that tells the session script (miracle-wm-session) to start
/// miracle again instead of ending the session. Keep this in sync with
/// RESTART_EXIT_CODE in the session scripts.
///
/// 75 is EX_TEMPFAIL from sysexits.h. It collides neither with the codes that
/// Mir exits with (0 and 1) nor with those reserved by the shell (126 and up).
int constexpr RESTART_EXIT_CODE = 75;

enum class ShutdownReason
{
    exit,
    restart
};

class ShutdownRequest
{
public:
    /// Records \p reason. Only the first request counts, as the compositor is
    /// already on its way down by the time that another one arrives.
    void request(ShutdownReason reason)
    {
        auto expected = State::none;
        state.compare_exchange_strong(expected, reason == ShutdownReason::restart ? State::restart : State::exit);
    }

    [[nodiscard]] ShutdownReason reason() const
    {
        return state.load() == State::restart ? ShutdownReason::restart : ShutdownReason::exit;
    }

private:
    enum class State
    {
        none,
        exit,
        restart
    };

    std::atomic<State> state { State::none };
};

}

#endif // MIRACLEWM_SHUTDOWN_REQUEST_H
