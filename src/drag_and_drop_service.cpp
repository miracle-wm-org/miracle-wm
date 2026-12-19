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

#define MIR_LOG_COMPONENT "drag_and_drop_service"

#include "drag_and_drop_service.h"
#include "abstract_workspace.h"
#include "command_controller.h"
#include "compositor_state.h"
#include "config.h"
#include "constants.h"
#include "feature_flags.h"
#include "geometry_helpers.h"
#include "output_manager.h"
#include "window_container.h"

#include <mir/log.h>
#include <miral/toolkit_event.h>

using namespace miracle;

DragAndDropService::DragAndDropService(
    std::shared_ptr<AbstractCommandController> const& command_controller,
    std::shared_ptr<Config> const& config,
    std::shared_ptr<OutputManager> const& output_manager) :
    command_controller { command_controller },
    config { config },
    output_manager { output_manager }
{
}

bool DragAndDropService::handle_pointer_event(CompositorState& state, float x, float y, MirPointerAction action, unsigned int modifiers, MirPointerButtons buttons)
{
    if (!config->drag_and_drop().enabled)
        return false;

    if (state.mode() == WindowManagerMode::dragging)
    {
        if (action == mir_pointer_action_button_up && (config->get_primary_button() & buttons) == 0)
        {
            stop_drag(state);
            return true;
        }

        // Only the container that accepted the drag may be dragged. If it has gone away, or
        // focus has moved elsewhere, the drag is over.
        auto const window_container = dragging.lock();
        if (!window_container || window_container != state.focused_container())
        {
            mir::log_warning("handle_drag_and_drop_pointer_event: dragged container is no longer focused");
            stop_drag(state);
            return false;
        }

        /// If we haven't moved since last time, there's nothing to do
        if (current_x == x && current_y == y)
            return true;

        current_x = x;
        current_y = y;

        // Drag the container to the new position
        float const diff_x = x - cursor_start_x;
        float const diff_y = y - cursor_start_y;
        window_container->drag(
            static_cast<int>(container_start_x + diff_x),
            static_cast<int>(container_start_y + diff_y));

        if (output_manager->focused()->active()->is_empty())
        {
            drag_to(window_container, output_manager->focused()->active().get());
            return true;
        }

        // Get the intersection and try to move ourselves there. We only care if we're intersecting
        // a leaf container, as those would be the only one in the grid.
        std::shared_ptr<WindowContainer> intersected = output_manager->focused()->intersect_leaf(x, y, true);
        if (!intersected)
        {
            last_intersected.reset();
            return true;
        }

        if (last_intersected.lock() == intersected)
            return true;

        last_intersected = intersected;
        drag_to(window_container, intersected);
        return true;
    }
    else if (action == mir_pointer_action_button_down)
    {
        if ((config->get_primary_button() & buttons) == 0)
            return false;

        uint command_modifiers = config->process_modifier(config->drag_and_drop().modifiers);
        if (command_modifiers != modifiers)
            return false;

        if (state.mode() != WindowManagerMode::normal)
        {
            mir::log_warning("Must be in normal mode before we can start dragging");
            return false;
        }

        if (output_manager->focused() == nullptr)
            return false;

        auto const intersected = output_manager->focused()->intersect(x, y);
        if (!intersected || intersected != state.focused_container())
            return false;

        std::optional<geom::Rectangle> fullscreen_area;
        if (intersected->is_fullscreen())
        {
            if (auto const window = intersected->window())
                fullscreen_area = geom::Rectangle { window->top_left(), window->size() };
        }

        if (!intersected->drag_start())
        {
            mir::log_warning("Cannot drag container");
            return false;
        }

        dragging = intersected;
        last_intersected.reset();
        command_controller->set_mode(WindowManagerMode::dragging);
        command_controller->select_container(intersected);
        cursor_start_x = x;
        cursor_start_y = y;
        auto const area = intersected->get_visible_area();
        container_start_x = miracle::geometry_helpers::gl::x(area.top_left);
        container_start_y = miracle::geometry_helpers::gl::y(area.top_left);
        current_x = x;
        current_y = y;

        if (fullscreen_area && !intersected->is_fullscreen()
            && fullscreen_area->size.width.as_int() > 0 && fullscreen_area->size.height.as_int() > 0)
        {
            float const rel_x = (x - miracle::geometry_helpers::gl::x(fullscreen_area->top_left))
                / miracle::geometry_helpers::gl::width(fullscreen_area->size);
            float const rel_y = (y - miracle::geometry_helpers::gl::y(fullscreen_area->top_left))
                / miracle::geometry_helpers::gl::height(fullscreen_area->size);
            container_start_x = x - rel_x * miracle::geometry_helpers::gl::width(area.size);
            container_start_y = y - rel_y * miracle::geometry_helpers::gl::height(area.size);
            intersected->drag(static_cast<int>(container_start_x), static_cast<int>(container_start_y));
        }
        return true;
    }

    return false;
}

void DragAndDropService::stop_drag(CompositorState const&)
{
    command_controller->set_mode(WindowManagerMode::normal);
    if (auto const window_container = dragging.lock())
        window_container->drag_stop();
    dragging.reset();
    last_intersected.reset();
}

void DragAndDropService::drag_to(
    std::shared_ptr<WindowContainer> const& dragging,
    std::shared_ptr<WindowContainer> const& to)
{
    if (dragging == to)
        return;

    if (dragging)
        dragging->move_to(*to);
}

void DragAndDropService::drag_to(
    std::shared_ptr<WindowContainer> const& dragging,
    AbstractWorkspace* workspace)
{
    auto const from = dragging->get_workspace();
    if (from.get() == workspace)
        return;

    // The container must be detached from its previous workspace before it is grafted
    // onto the new one. Otherwise, the old workspace keeps a reference to the container
    // in its tree and will continue to lay it out (and hide it on a workspace switch).
    if (from)
        from->delete_container(dragging);

    workspace->graft(dragging);
}
