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

#ifndef MIRACLE_WM_POINTER_GRAB_H
#define MIRACLE_WM_POINTER_GRAB_H

#include <memory>
#include <mir/geometry/rectangle.h>
#include <optional>

namespace miracle
{
class WindowContainer;

namespace pointer_grab
{
    /// Where to place a window of size [restored] so that the cursor at ([x], [y]) keeps
    /// the relative position that it had on the [fullscreen] area.
    /// @returns std::nullopt if [fullscreen] is empty
    std::optional<mir::geometry::Point> anchor_to_cursor(
        mir::geometry::Rectangle const& fullscreen,
        mir::geometry::Size const& restored,
        float x,
        float y);

    /// Prepares [container] to be grabbed by the pointer at ([x], [y]) for a move
    /// or a resize, returning the logical area that the grab should start from.
    ///
    /// A fullscreen container leaves fullscreen (without animation, so that the restore
    /// does not fight the pointer) and is repositioned so that the cursor sits at the same
    /// relative position on the restored container as it did on the fullscreen one.
    ///
    /// Tiled containers are moved via their parent, so they are left untouched.
    mir::geometry::Rectangle begin(std::shared_ptr<WindowContainer> const& container, float x, float y);
}
}

#endif // MIRACLE_WM_POINTER_GRAB_H
