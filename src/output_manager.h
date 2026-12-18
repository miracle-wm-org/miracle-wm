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

#ifndef MIRACLE_WM_OUTPUT_MANAGER_H
#define MIRACLE_WM_OUTPUT_MANAGER_H

#include "direction.h"
#include "output_factory_interface.h"

#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <mir/geometry/rectangle.h>
#include <vector>

namespace mir::time
{
class Alarm;
}

namespace miracle
{
class AbstractOutput;
class WorkspaceManager;

/// Provides the timing for deferring the reassignment of a disconnected
/// output's workspaces.
///
/// See also:
///  - [miracle::OutputManager::remove]
class OutputReassignmentScheduler
{
public:
    virtual ~OutputReassignmentScheduler() = default;

    /// How long a disconnected output keeps its workspaces while waiting to
    /// be reconnected. A zero duration reassigns them immediately.
    [[nodiscard]] virtual std::chrono::milliseconds grace_period() const = 0;

    /// Creates an alarm that is not yet scheduled.
    ///
    /// When the alarm fires, \p callback must be invoked on the window
    /// management thread while the window management lock is held.
    virtual std::unique_ptr<mir::time::Alarm> create_alarm(std::function<void()> const& callback) = 0;
};

/// Manages the collection of outputs that exist in the compositor.
///
/// Each of these outputs contains a list of workspaces, which in turn contains
/// a list trees of containers.
///
/// See also:
///  - [miracle::OutputInterface], the interface held in this manager
class OutputManager
{
public:
    /// \param output_factory creates the outputs
    /// \param scheduler defers the reassignment of a disconnected output's
    ///                  workspaces. When null, they are reassigned immediately.
    explicit OutputManager(
        std::unique_ptr<OutputFactoryInterface> output_factory,
        std::unique_ptr<OutputReassignmentScheduler> scheduler = nullptr);
    ~OutputManager();

    /// Advise that an output was connected.
    ///
    /// If an output with the same \p name was recently disconnected and is
    /// still within its grace period, that output is restored along with its
    /// workspaces.
    std::shared_ptr<AbstractOutput> create(
        std::string name,
        int id,
        mir::geometry::Rectangle area,
        WorkspaceManager& workspace_manager);
    void update(int id, mir::geometry::Rectangle area);

    /// Advise that an output was disconnected.
    ///
    /// The output keeps its workspaces for the scheduler's grace period so
    /// that they are restored to it if it reconnects (e.g. after waking from
    /// sleep, when outputs come back one at a time). Once the grace period
    /// elapses, the workspaces are moved to a connected output.
    bool remove(int id, WorkspaceManager& workspace_manager);

    /// The connected outputs.
    [[nodiscard]] std::vector<std::shared_ptr<AbstractOutput>> const& outputs() const;

    /// The connected outputs followed by the disconnected outputs that are
    /// still holding on to their workspaces during their grace period.
    [[nodiscard]] std::vector<std::shared_ptr<AbstractOutput>> outputs_including_disconnected() const;
    bool focus(int id);
    bool unfocus(int id);
    std::shared_ptr<AbstractOutput> focused();
    std::shared_ptr<AbstractOutput> primary();
    std::shared_ptr<AbstractOutput> non_primary();
    std::shared_ptr<AbstractOutput> prev();
    std::shared_ptr<AbstractOutput> next();
    std::shared_ptr<AbstractOutput> next(Direction direction);
    std::shared_ptr<AbstractOutput> next_in_list(std::vector<std::string> const& names);
    std::shared_ptr<AbstractOutput> from(int id);

private:
    /// An output that was disconnected but still holds its workspaces.
    struct DisconnectedOutput
    {
        std::shared_ptr<AbstractOutput> output;
        WorkspaceManager* workspace_manager;
        std::unique_ptr<mir::time::Alarm> alarm;
        uint64_t token;
    };

    std::unique_ptr<OutputFactoryInterface> output_factory;
    std::unique_ptr<OutputReassignmentScheduler> scheduler;
    std::vector<std::shared_ptr<AbstractOutput>> outputs_;
    std::vector<DisconnectedOutput> disconnected_;
    std::weak_ptr<AbstractOutput> focused_;
    uint64_t next_disconnected_token = 0;

    /// Expires alongside this object so that alarm callbacks that were already
    /// queued can tell that it is gone.
    std::shared_ptr<int> lifetime = std::make_shared<int>(0);

    bool focus_internal(int id);
    bool unfocus_internal(int id);
    [[nodiscard]] std::chrono::milliseconds grace_period() const;

    /// Holds on to \p output and its workspaces until it reconnects or its
    /// grace period elapses.
    void defer_reassignment(std::shared_ptr<AbstractOutput> const& output, WorkspaceManager& workspace_manager);

    /// Called when the grace period of the disconnected output identified by
    /// \p token elapses.
    void on_grace_period_elapsed(uint64_t token);

    /// Reschedule the grace period of any disconnected output that elapsed
    /// while there was no connected output to move its workspaces to.
    void reschedule_elapsed();

    /// Moves every workspace on \p from to \p to. \p from must still be
    /// reachable from [outputs_including_disconnected] while this runs.
    static void move_workspaces(AbstractOutput& from, AbstractOutput& to, WorkspaceManager& workspace_manager);
};

}

#endif // MIRACLE_WM_OUTPUT_MANAGER_H
