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

#include "pointer_grab.h"
#include "window_container.h"

namespace miracle
{

std::optional<geom::Point> pointer_grab::anchor_to_cursor(
    geom::Rectangle const& fullscreen,
    geom::Size const& restored,
    float x,
    float y)
{
    int const fullscreen_width = fullscreen.size.width.as_int();
    int const fullscreen_height = fullscreen.size.height.as_int();
    if (fullscreen_width <= 0 || fullscreen_height <= 0)
        return std::nullopt;

    float const rel_x = (x - static_cast<float>(fullscreen.top_left.x.as_int())) / static_cast<float>(fullscreen_width);
    float const rel_y = (y - static_cast<float>(fullscreen.top_left.y.as_int())) / static_cast<float>(fullscreen_height);
    return geom::Point {
        static_cast<int>(x - rel_x * static_cast<float>(restored.width.as_int())),
        static_cast<int>(y - rel_y * static_cast<float>(restored.height.as_int()))
    };
}

geom::Rectangle pointer_grab::begin(std::shared_ptr<WindowContainer> const& container, float x, float y)
{
    if (Container::as_leaf(container) || !container->is_fullscreen())
        return container->get_logical_area();

    auto const fullscreen_area = container->get_logical_area();
    if (!container->exit_fullscreen(false))
        return fullscreen_area;

    auto area = container->get_logical_area();
    if (auto const top_left = anchor_to_cursor(fullscreen_area, area.size, x, y))
    {
        area.top_left = *top_left;
        container->move_to(area.top_left.x.as_int(), area.top_left.y.as_int(), false);
    }
    return area;
}

}
