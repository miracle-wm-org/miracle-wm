/**
Copyright (C) 2025  Matthew Kosarek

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

#ifndef MIRACLE_WM_STUB_OUTPUT_REASSIGNMENT_SCHEDULER_H
#define MIRACLE_WM_STUB_OUTPUT_REASSIGNMENT_SCHEDULER_H

#include "output_manager.h"

#include <mir/time/alarm.h>
#include <stdexcept>

namespace miracle
{
namespace test
{
    /// Has no grace period, so disconnected outputs have their workspaces
    /// reassigned immediately and no alarm is ever created.
    class StubOutputReassignmentScheduler : public OutputReassignmentScheduler
    {
    public:
        [[nodiscard]] std::chrono::milliseconds grace_period() const override
        {
            return std::chrono::milliseconds::zero();
        }

        std::unique_ptr<mir::time::Alarm> create_alarm(std::function<void()> const&) override
        {
            throw std::logic_error("StubOutputReassignmentScheduler does not create alarms");
        }
    };
}
}

#endif // MIRACLE_WM_STUB_OUTPUT_REASSIGNMENT_SCHEDULER_H
