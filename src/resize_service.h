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

#ifndef MIRACLE_RESIZE_SERVICE_H
#define MIRACLE_RESIZE_SERVICE_H

#include "command_controller.h"
#include "compositor_state.h"
#include "config.h"
#include "output_manager.h"
#include <mir/geometry/point.h>
#include <mir/geometry/size.h>
#include <optional>

namespace miracle
{

class ResizeService
{
public:
    ResizeService(
        std::shared_ptr<AbstractCommandController> const& command_controller,
        std::shared_ptr<Config> const& config,
        std::shared_ptr<CompositorState> const& state,
        std::shared_ptr<OutputManager> const& output_manager);

    /// Drives a resize that is in progress. Otherwise, begins one if the pointer resize
    /// modifiers are held and the secondary button was pressed over a container, in which
    /// case the corner of the container nearest to the pointer is the one that is dragged.
    ///
    /// \returns true if the event was consumed
    bool handle_pointer_event(float x, float y, MirPointerAction action, unsigned int modifiers, MirPointerButtons buttons);

    /// Begins a resize that was requested by the client, e.g. from its decorations.
    void handle_request_resize(std::shared_ptr<WindowContainer> const& container, MirPointerAction action, MirResizeEdge edge, float x, float y);

    /// Abandons a resize that is in progress, leaving the window as it is now.
    void cancel();

private:
    void begin(std::shared_ptr<WindowContainer> const& container, MirResizeEdge edge, float x, float y);
    bool try_begin_from_pointer(float x, float y, MirPointerAction action, unsigned int modifiers, MirPointerButtons buttons);
    void stop();

    std::shared_ptr<AbstractCommandController> command_controller;
    std::shared_ptr<Config> config;
    std::shared_ptr<CompositorState> state;
    std::shared_ptr<OutputManager> output_manager;

    std::mutex mutex_;
    std::weak_ptr<WindowContainer> resizing_container;
    MirResizeEdge resize_edge = mir_resize_edge_none;
    bool is_resizing = false;
    /// The button that is held to continue a resize that was begun by the pointer
    /// resize binding. Unset when the resize was requested by the client.
    std::optional<MirPointerButton> held_button;
    float last_x = 0;
    float last_y = 0;
    // For floating windows: accumulated position+size (miral-style, never re-read from constrained window)
    mir::geometry::Point resize_top_left;
    mir::geometry::Size resize_size;
};

} // namespace miracle

#endif // MIRACLE_RESIZE_SERVICE_H
