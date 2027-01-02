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

#include "grid_layout.h"

#include <algorithm>
#include <cmath>
#include <optional>
#include <tuple>

namespace geom = mir::geometry;
using miracle::carousel_layout::Placement;

namespace
{
struct Row
{
    size_t first = 0;
    size_t count = 0;
    /// Unscaled sum of the row's window widths, and its tallest window.
    float width = 0.f;
    float height = 0.f;
};

struct Size
{
    float width;
    float height;
};

/// Splits \p sizes, in order, into \p row_count rows of as equal a count as
/// possible, with any shortfall landing on the last rows.
std::vector<Row> split(std::vector<Size> const& sizes, size_t row_count)
{
    auto const base = sizes.size() / row_count;
    auto const extra = sizes.size() % row_count;

    std::vector<Row> rows;
    rows.reserve(row_count);
    size_t next = 0;
    for (size_t r = 0; r < row_count; ++r)
    {
        Row row { .first = next, .count = base + (r < extra ? 1 : 0) };
        for (size_t i = row.first; i < row.first + row.count; ++i)
        {
            row.width += sizes[i].width;
            row.height = std::max(row.height, sizes[i].height);
        }

        next += row.count;
        rows.push_back(row);
    }

    return rows;
}

std::vector<Size> sizes_of(std::vector<geom::Rectangle> const& windows)
{
    std::vector<Size> sizes;
    sizes.reserve(windows.size());
    for (auto const& window : windows)
    {
        sizes.push_back(Size {
            static_cast<float>(std::max(window.size.width.as_value(), 1)),
            static_cast<float>(std::max(window.size.height.as_value(), 1)) });
    }

    return sizes;
}

/// Indices into \p windows, ordered so that [split] into \p row_count rows
/// puts the topmost windows in the first row, and so on down, with every row
/// running left to right.
std::vector<size_t> by_position(std::vector<geom::Rectangle> const& windows, size_t row_count)
{
    // Twice the center, to stay in integers.
    auto const x_of = [&](size_t i)
    {
        return 2 * windows[i].top_left.x.as_value() + windows[i].size.width.as_value();
    };
    auto const y_of = [&](size_t i)
    {
        return 2 * windows[i].top_left.y.as_value() + windows[i].size.height.as_value();
    };

    std::vector<size_t> order(windows.size());
    for (size_t i = 0; i < order.size(); ++i)
        order[i] = i;

    std::ranges::sort(order, [&](size_t a, size_t b)
    {
        return std::tuple { y_of(a), x_of(a), a } < std::tuple { y_of(b), x_of(b), b };
    });

    auto const base = order.size() / row_count;
    auto const extra = order.size() % row_count;
    auto first = order.begin();
    for (size_t r = 0; r < row_count; ++r)
    {
        auto const last = first + static_cast<long>(base + (r < extra ? 1 : 0));
        std::sort(first, last, [&](size_t a, size_t b)
        {
            return std::tuple { x_of(a), y_of(a), a } < std::tuple { x_of(b), y_of(b), b };
        });
        first = last;
    }

    return order;
}

/// The largest scale at which \p rows fit inside \p width by \p height.
float scale_of(std::vector<Row> const& rows, float width, float height, miracle::grid_layout::Options const& options)
{
    float total_height = 0.f;
    float scale = options.max_scale;
    for (auto const& row : rows)
    {
        auto const available = std::max(width - static_cast<float>(row.count - 1) * options.gap, 1.f);
        scale = std::min(scale, available / row.width);
        total_height += row.height;
    }

    auto const available = std::max(height - static_cast<float>(rows.size() - 1) * options.gap, 1.f);
    return std::min(scale, available / total_height);
}
}

std::vector<Placement> miracle::grid_layout::compute(
    geom::Rectangle const& bounds,
    std::vector<geom::Rectangle> const& windows,
    Options const& options)
{
    if (windows.empty())
        return {};

    auto const bounds_width = static_cast<float>(std::max(bounds.size.width.as_value(), 1));
    auto const bounds_height = static_cast<float>(std::max(bounds.size.height.as_value(), 1));
    auto const center_x = static_cast<float>(bounds.top_left.x.as_value()) + bounds_width / 2.f;
    auto const center_y = static_cast<float>(bounds.top_left.y.as_value()) + bounds_height / 2.f;
    auto const usable_width = bounds_width * options.usable_fraction;
    auto const usable_height = bounds_height * options.usable_fraction;

    auto const sizes = sizes_of(windows);

    std::vector<Row> rows;
    float scale = 0.f;
    for (size_t row_count = 1; row_count <= sizes.size(); ++row_count)
    {
        auto candidate = split(sizes, row_count);
        auto const candidate_scale = scale_of(candidate, usable_width, usable_height, options);
        if (candidate_scale > scale)
        {
            scale = candidate_scale;
            rows = std::move(candidate);
        }
    }

    float total_height = static_cast<float>(rows.size() - 1) * options.gap;
    for (auto const& row : rows)
        total_height += row.height * scale;

    std::vector<Placement> result;
    result.reserve(sizes.size());
    float y = center_y - total_height / 2.f;
    for (auto const& row : rows)
    {
        auto const row_width = row.width * scale + static_cast<float>(row.count - 1) * options.gap;
        auto const row_height = row.height * scale;
        float x = center_x - row_width / 2.f;
        for (size_t i = row.first; i < row.first + row.count; ++i)
        {
            auto const width = sizes[i].width * scale;
            auto const height = sizes[i].height * scale;
            result.push_back(Placement {
                .x = x,
                .y = y + (row_height - height) / 2.f,
                .width = width,
                .height = height,
                .opacity = 1.f });
            x += width + options.gap;
        }

        y += row_height + options.gap;
    }

    return result;
}

std::vector<size_t> miracle::grid_layout::arrange(
    geom::Rectangle const& bounds,
    std::vector<geom::Rectangle> const& windows,
    Options const& options)
{
    auto const usable_width = static_cast<float>(std::max(bounds.size.width.as_value(), 1)) * options.usable_fraction;
    auto const usable_height = static_cast<float>(std::max(bounds.size.height.as_value(), 1)) * options.usable_fraction;
    auto const sizes = sizes_of(windows);

    // Which windows share a row depends on how many rows there are, so every
    // row count is ordered for itself and the one that fits biggest wins.
    std::vector<size_t> best;
    float scale = 0.f;
    for (size_t row_count = 1; row_count <= windows.size(); ++row_count)
    {
        auto order = by_position(windows, row_count);
        std::vector<Size> ordered;
        ordered.reserve(order.size());
        for (auto const i : order)
            ordered.push_back(sizes[i]);

        auto const candidate_scale = scale_of(split(ordered, row_count), usable_width, usable_height, options);
        if (candidate_scale > scale)
        {
            scale = candidate_scale;
            best = std::move(order);
        }
    }

    return best;
}

size_t miracle::grid_layout::vertical_neighbour(
    std::vector<Placement> const& slots,
    size_t index,
    int direction)
{
    if (index >= slots.size() || direction == 0)
        return index;

    // Every slot of a row shares the row's vertical center.
    constexpr float SAME_ROW = 0.5f;
    auto const center_x = [](Placement const& slot)
    {
        return slot.x + slot.width / 2.f;
    };
    auto const center_y = [](Placement const& slot)
    {
        return slot.y + slot.height / 2.f;
    };

    // How far each slot's row is ahead in the direction of travel. The nearest
    // row ahead wins; with none ahead, the furthest one behind is the wrap.
    float const sign = direction > 0 ? 1.f : -1.f;
    float const here = center_y(slots[index]);
    std::optional<float> ahead;
    std::optional<float> behind;
    for (auto const& slot : slots)
    {
        auto const distance = (center_y(slot) - here) * sign;
        if (distance > SAME_ROW)
            ahead = ahead ? std::min(*ahead, distance) : distance;
        else if (distance < -SAME_ROW)
            behind = behind ? std::min(*behind, distance) : distance;
    }

    auto const offset = ahead ? ahead : behind;
    if (!offset)
        return index;

    size_t best = index;
    std::optional<float> best_distance;
    for (size_t i = 0; i < slots.size(); ++i)
    {
        if (std::abs((center_y(slots[i]) - here) * sign - *offset) > SAME_ROW)
            continue;

        auto const distance = std::abs(center_x(slots[i]) - center_x(slots[index]));
        if (!best_distance || distance < *best_distance)
        {
            best = i;
            best_distance = distance;
        }
    }

    return best;
}

Placement miracle::grid_layout::rest(Placement const& slot, Options const& options)
{
    auto const width = slot.width / options.hover_scale;
    auto const height = slot.height / options.hover_scale;
    return Placement {
        .x = slot.x + (slot.width - width) / 2.f,
        .y = slot.y + (slot.height - height) / 2.f,
        .width = width,
        .height = height,
        .opacity = slot.opacity
    };
}
