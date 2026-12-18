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

#define MIR_LOG_COMPONENT "output_manager"

#include "output_manager.h"
#include "abstract_output.h"
#include "abstract_workspace.h"
#include "output_factory_interface.h"
#include "workspace_manager.h"

#include <algorithm>
#include <mir/log.h>
#include <mir/time/alarm.h>

using namespace miracle;

OutputManager::OutputManager(
    std::unique_ptr<OutputFactoryInterface> output_factory,
    std::unique_ptr<OutputReassignmentScheduler> scheduler) :
    output_factory(std::move(output_factory)),
    scheduler(std::move(scheduler))
{
}

OutputManager::~OutputManager() = default;

std::shared_ptr<AbstractOutput> OutputManager::create(
    std::string name, int id, mir::geometry::Rectangle area, WorkspaceManager& workspace_manager)
{
    // When every output has been disconnected, the last one stays behind as a
    // defunct placeholder that holds on to all of the workspaces.
    bool const has_placeholder = outputs_.size() == 1 && outputs_[0]->is_defunct();

    // Hands the placeholder's workspaces over to the grace period so that the
    // placeholder can still take them back if it is the next to reconnect.
    auto const release_placeholder = [&]
    {
        auto const placeholder = outputs_[0];
        outputs_.clear();
        defer_reassignment(placeholder, workspace_manager);
    };

    auto const reconnected = std::find_if(disconnected_.begin(), disconnected_.end(), [&](DisconnectedOutput const& disconnected)
    {
        return disconnected.output->name() == name;
    });

    if (reconnected != disconnected_.end())
    {
        // The output came back before its grace period elapsed (e.g. when waking
        // from sleep), so it takes back the workspaces that it was holding.
        mir::log_info("Output %s reconnected within its grace period, restoring its workspaces", name.c_str());
        auto const output = reconnected->output;
        disconnected_.erase(reconnected);
        if (has_placeholder)
            release_placeholder();

        output->unset_defunct();
        output->set_info(id, name);
        output->update_area(area);
        if (auto const active = output->active())
            active->set_containers_shown(true);
        outputs_.push_back(output);
    }
    else if (has_placeholder && (outputs_[0]->name() == name || grace_period() <= std::chrono::milliseconds::zero()))
    {
        outputs_[0]->unset_defunct();
        outputs_[0]->set_info(id, name);
        outputs_[0]->update_area(area);
    }
    else
    {
        if (has_placeholder)
            release_placeholder();

        auto const created = output_factory->create(name, id, area);
        outputs_.push_back(created);
        if (created)
            workspace_manager.request_first_available_workspace(created.get());
    }

    if (focused_.expired())
        focus_internal(outputs_.back()->id());

    reschedule_elapsed();
    return outputs_.back();
}

void OutputManager::update(int id, mir::geometry::Rectangle area)
{
    for (auto const& output : outputs_)
    {
        if (output->id() == id)
        {
            output->update_area(area);
            return;
        }
    }
}

bool OutputManager::remove(int id, WorkspaceManager& workspace_manager)
{
    auto const it = std::find_if(outputs_.begin(), outputs_.end(), [id](std::shared_ptr<AbstractOutput> const& output)
    {
        return output->id() == id;
    });
    if (it == outputs_.end())
        return false;

    auto const output = *it;
    bool const was_focused = output == focused_.lock();
    if (was_focused)
        unfocus_internal(id);

    if (outputs_.size() == 1)
    {
        output->set_defunct();
        return true;
    }

    // Find the next available output
    auto const next = it + 1 == outputs_.end() ? outputs_.front() : *(it + 1);

    if (grace_period() <= std::chrono::milliseconds::zero())
    {
        move_workspaces(*output, *next, workspace_manager);
        focus(next->id());
        std::erase(outputs_, output);
        return true;
    }

    outputs_.erase(it);
    defer_reassignment(output, workspace_manager);

    if (was_focused)
    {
        // Focus must not linger on a window that is no longer on screen.
        focus_internal(next->id());
        if (auto const active = next->active())
            active->select_window();
    }

    return true;
}

std::vector<std::shared_ptr<AbstractOutput>> OutputManager::outputs_including_disconnected() const
{
    auto result = outputs_;
    for (auto const& disconnected : disconnected_)
        result.push_back(disconnected.output);
    return result;
}

std::chrono::milliseconds OutputManager::grace_period() const
{
    if (!scheduler)
        return std::chrono::milliseconds::zero();

    return scheduler->grace_period();
}

void OutputManager::defer_reassignment(std::shared_ptr<AbstractOutput> const& output, WorkspaceManager& workspace_manager)
{
    auto const grace = grace_period();
    mir::log_info("Output %s disconnected, its workspaces will be reassigned in %lldms unless it reconnects",
        output->name().c_str(), static_cast<long long>(grace.count()));

    output->set_defunct();

    // The windows are not on any screen anymore, so take them out of the scene
    // until either the output reconnects or they move to another output.
    if (auto const active = output->active())
        active->set_containers_shown(false);

    auto const token = next_disconnected_token++;
    auto alarm = scheduler->create_alarm([this, token, weak_lifetime = std::weak_ptr<int>(lifetime)]
    {
        if (weak_lifetime.lock())
            on_grace_period_elapsed(token);
    });
    alarm->reschedule_in(grace);
    disconnected_.push_back({ output, &workspace_manager, std::move(alarm), token });
}

void OutputManager::on_grace_period_elapsed(uint64_t token)
{
    auto const it = std::find_if(disconnected_.begin(), disconnected_.end(), [token](DisconnectedOutput const& disconnected)
    {
        return disconnected.token == token;
    });
    if (it == disconnected_.end())
        return;

    auto target = focused();
    if (!target || target->is_defunct())
    {
        target = nullptr;
        for (auto const& output : outputs_)
        {
            if (!output->is_defunct())
            {
                target = output;
                break;
            }
        }
    }

    // With nowhere to put them, the workspaces keep waiting. The grace period
    // starts over once an output is connected.
    if (!target)
        return;

    auto const output = it->output;
    auto& workspace_manager = *it->workspace_manager;
    mir::log_info("Grace period for output %s elapsed, moving its workspaces to output %s",
        output->name().c_str(), target->name().c_str());

    // The output must remain discoverable while its workspaces are moved, so it is
    // only forgotten afterwards.
    move_workspaces(*output, *target, workspace_manager);
    std::erase_if(disconnected_, [token](DisconnectedOutput const& disconnected)
    {
        return disconnected.token == token;
    });
}

void OutputManager::reschedule_elapsed()
{
    for (auto const& disconnected : disconnected_)
    {
        if (disconnected.alarm->state() != mir::time::Alarm::pending)
            disconnected.alarm->reschedule_in(grace_period());
    }
}

void OutputManager::move_workspaces(AbstractOutput& from, AbstractOutput& to, WorkspaceManager& workspace_manager)
{
    // Find the workspace ids. The active workspace goes last so that the
    // output doesn't reselect a replacement for it on every intermediate move.
    std::vector<uint32_t> workspaces;
    auto const active = from.active();
    for (auto const& workspace : from.get_workspaces())
    {
        if (workspace != active)
            workspaces.push_back(workspace->id());
    }
    if (active)
        workspaces.push_back(active->id());

    for (auto const workspace_id : workspaces)
        workspace_manager.move_workspace_to_output(workspace_id, &to);

    // Moving the active workspace away gives [from] a new, empty workspace to
    // show instead. Nothing will ever show it, so delete it.
    std::vector<uint32_t> leftovers;
    for (auto const& workspace : from.get_workspaces())
        leftovers.push_back(workspace->id());
    for (auto const workspace_id : leftovers)
        workspace_manager.delete_workspace(workspace_id);
}

std::vector<std::shared_ptr<AbstractOutput>> const& OutputManager::outputs() const
{
    return outputs_;
}

bool OutputManager::focus(int id)
{
    return focus_internal(id);
}

bool OutputManager::focus_internal(int id)
{
    for (auto const& output : outputs_)
    {
        if (output->id() == id)
        {
            focused_ = output;
            return true;
        }
    }

    return false;
}

bool OutputManager::unfocus(int id)
{
    return unfocus_internal(id);
}

bool OutputManager::unfocus_internal(int id)
{
    if (focused_.expired())
        return false;

    if (focused_.lock()->id() != id)
        return false;

    focused_.reset();
    return true;
}

std::shared_ptr<AbstractOutput> OutputManager::focused()
{
    return focused_.lock();
}

std::shared_ptr<AbstractOutput> OutputManager::primary()
{
    for (auto const& output : outputs_)
    {
        if (output->is_primary())
            return output;
    }

    return nullptr;
}

std::shared_ptr<AbstractOutput> OutputManager::non_primary()
{
    for (auto const& output : outputs_)
    {
        if (!output->is_primary())
            return output;
    }

    return nullptr;
}

std::shared_ptr<AbstractOutput> OutputManager::prev()
{
    for (size_t i = outputs_.size() - 1;; i--)
    {
        if (outputs_[i] == focused_.lock())
        {
            auto const j = i == 0 ? outputs_.size() - 1 : i - 1;
            return outputs_[j];
        }

        if (i == 0)
            break;
    }

    return focused_.lock();
}

std::shared_ptr<AbstractOutput> OutputManager::next()
{
    for (size_t i = 0; i < outputs_.size(); i++)
    {
        auto const& output = outputs_[i];
        if (output == focused_.lock())
        {
            if (i + 1 == outputs_.size())
                return outputs_[0];
            else
                return outputs_[i + 1];
        }
    }

    return focused_.lock();
}

std::shared_ptr<AbstractOutput> OutputManager::next(Direction direction)
{
    auto const active = focused_.lock();
    if (!active)
        return nullptr;

    auto const& active_area = active->get_area();
    for (auto const& output : outputs_)
    {
        if (output == active)
            continue;

        auto const& other_area = output->get_area();
        switch (direction)
        {
        case Direction::left:
        {
            if (active_area.top_left.x.as_int() == (other_area.top_left.x.as_int() + other_area.size.width.as_int()))
            {
                return output;
            }
            break;
        }
        case Direction::right:
        {
            if (active_area.top_left.x.as_int() + active_area.size.width.as_int() == other_area.top_left.x.as_int())
            {
                return output;
            }
            break;
        }
        case Direction::up:
        {
            if (active_area.top_left.y.as_int() == (other_area.top_left.y.as_int() + other_area.size.height.as_int()))
            {
                return output;
            }
            break;
        }
        case Direction::down:
        {
            if (active_area.top_left.y.as_int() + active_area.size.height.as_int() == other_area.top_left.y.as_int())
            {
                return output;
            }
            break;
        }
        default:
            return active;
        }
    }

    return active;
}

std::shared_ptr<AbstractOutput> OutputManager::next_in_list(std::vector<std::string> const& names)
{
    if (names.empty())
        return focused();

    auto const current_name = focused()->name();
    size_t next = 0;
    for (size_t i = 0; i < names.size(); i++)
    {
        if (names[i] == current_name)
        {
            next = i + 1;
            break;
        }
    }

    if (next == names.size())
        next = 0;

    for (auto const& output : outputs_)
    {
        if (output->name() == names[next])
            return output;
    }

    return focused_.lock();
}

std::shared_ptr<AbstractOutput> OutputManager::from(int id)
{
    for (auto const& output : outputs_)
    {
        if (output->id() == id)
            return output;
    }

    return nullptr;
}