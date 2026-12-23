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

#include "window_helpers.h"

namespace geom = mir::geometry;

miral::WindowSpecification miracle::window_helpers::copy_from(miral::WindowInfo const& info)
{
    miral::WindowSpecification spec;
    spec.name() = info.name();
    spec.state() = info.state();
    spec.type() = info.type();
    spec.parent() = info.parent();
    spec.min_width() = info.min_width();
    spec.max_width() = info.max_width();
    spec.min_height() = info.min_height();
    spec.max_height() = info.max_height();
    spec.width_inc() = info.width_inc();
    spec.height_inc() = info.height_inc();
    spec.min_aspect() = info.min_aspect();
    spec.max_aspect() = info.max_aspect();
    spec.preferred_orientation() = info.preferred_orientation();
    spec.confine_pointer() = info.confine_pointer();
    spec.shell_chrome() = info.shell_chrome();
    spec.userdata() = info.userdata();
    spec.attached_edges() = info.attached_edges();
    if (info.exclusive_rect())
    {
        spec.exclusive_rect() = info.exclusive_rect();
    }
    spec.application_id() = info.application_id();
    spec.focus_mode() = info.focus_mode();
    spec.visible_on_lock_screen() = info.visible_on_lock_screen();
    return spec;
}

void miracle::window_helpers::defer_state(
    std::optional<RestoreResult>& pending, MirWindowState requested, MirWindowState resolved)
{
    /// Mir requests [mir_window_state_restored] whenever a client commits a buffer to
    /// a hidden surface, as it takes the commit to mean that the client wants to be
    /// mapped. That says nothing about the state that the window should be shown in, so
    /// it does not replace the state that the window was hidden with. A client that
    /// changes its own state while it is hidden is never reported as restored, because
    /// Mir reports the state of a hidden surface as [mir_window_state_hidden].
    if (!pending)
        pending = RestoreResult { resolved };
    else if (requested != mir_window_state_restored)
        pending->state = resolved;
}

bool miracle::window_helpers::is_background(miral::WindowInfo const& info)
{
    auto constexpr all_edges = static_cast<MirPlacementGravity>(
        mir_placement_gravity_north | mir_placement_gravity_south
        | mir_placement_gravity_east | mir_placement_gravity_west);
    return info.depth_layer() < mir_depth_layer_application
        && (info.attached_edges() & all_edges) == all_edges;
}
