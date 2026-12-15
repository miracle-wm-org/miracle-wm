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

#ifndef MIRACLE_WM_RESIZE_MATH_H
#define MIRACLE_WM_RESIZE_MATH_H

#include "tessellation_helpers.h"

#include <algorithm>
#include <mir/geometry/rectangle.h>
#include <mir/geometry/size.h>

/// GL-free geometry for drawing a window while an animation resizes it.
namespace miracle::resize
{

/// Where the content of a window that is being resized is drawn.
///
/// The window is drawn at its animated size, but never smaller than its
/// \p min_size: a window cannot be made smaller than that, so below it the
/// content keeps its size and is only cut off by the animated clip area,
/// rather than being squashed into it. Both \p clip_area and \p min_size
/// include the window's margins, which hold the border and are taken off of
/// the result to give the area of the content alone.
inline mir::gl::RectF content_destination(
    mir::geometry::Rectangle const& clip_area,
    mir::geometry::Size const& min_size,
    mir::geometry::Size const& margins)
{
    float const width = static_cast<float>(std::max(clip_area.size.width.as_int(), min_size.width.as_int()));
    float const height = static_cast<float>(std::max(clip_area.size.height.as_int(), min_size.height.as_int()));
    float const margin_x = static_cast<float>(std::max(margins.width.as_int(), 0)) / 2.f;
    float const margin_y = static_cast<float>(std::max(margins.height.as_int(), 0)) / 2.f;
    return {
        static_cast<float>(clip_area.top_left.x.as_int()) + margin_x,
        static_cast<float>(clip_area.top_left.y.as_int()) + margin_y,
        std::max(width - 2.f * margin_x, 1.f),
        std::max(height - 2.f * margin_y, 1.f)
    };
}

}

#endif // MIRACLE_WM_RESIZE_MATH_H
