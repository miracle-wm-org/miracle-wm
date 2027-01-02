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

#ifndef GRID_LAYOUT_H
#define GRID_LAYOUT_H

#include "carousel_layout.h"

#include <mir/geometry/rectangle.h>
#include <vector>

namespace miracle::grid_layout
{

struct Options
{
    /// Fraction of the bounds, on each axis, that the grid may occupy.
    float usable_fraction = 0.9f;
    /// Gap between neighbouring slots, on both axes.
    float gap = 24.f;
    /// A slot is never larger than this fraction of its window's real size.
    float max_scale = 1.f;
    /// How much bigger a slot is than the window resting in it.
    float hover_scale = 1.08f;
};

/// Lays \p windows out in rows centered on the middle of \p bounds, so that
/// every one of them fits on screen at once.
///
/// All windows share one scale, so aspect ratios and relative sizes are
/// preserved. The row count is whichever yields the largest scale.
///
/// A returned slot is the size its window is drawn at when emphasized; see
/// [rest] for the size it is drawn at otherwise. Slots never overlap.
///
/// \returns one slot per input window, in input order, filled row by row.
std::vector<carousel_layout::Placement> compute(
    mir::geometry::Rectangle const& bounds,
    std::vector<mir::geometry::Rectangle> const& windows,
    Options const& options);

/// The order to hand \p windows to [compute] in so that each lands near where
/// it really is: rows are filled top to bottom by the windows' vertical
/// centers, and each row left to right by their horizontal centers.
///
/// \returns indices into \p windows, in layout order.
std::vector<size_t> arrange(
    mir::geometry::Rectangle const& bounds,
    std::vector<mir::geometry::Rectangle> const& windows,
    Options const& options);

/// The slot to move to from \p index when stepping one row up (\p direction
/// below zero) or down (above zero): the horizontally nearest slot of the
/// adjacent row, wrapping from the last row to the first and back.
///
/// \returns \p index when there is only one row.
size_t vertical_neighbour(
    std::vector<carousel_layout::Placement> const& slots,
    size_t index,
    int direction);

/// \p slot shrunk about its center by \p Options::hover_scale.
carousel_layout::Placement rest(carousel_layout::Placement const& slot, Options const& options);

}

#endif
