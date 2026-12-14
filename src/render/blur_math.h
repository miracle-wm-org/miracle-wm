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

#ifndef MIRACLE_WM_BLUR_MATH_H
#define MIRACLE_WM_BLUR_MATH_H

#include <algorithm>
#include <cmath>
#include <glm/glm.hpp>
#include <limits>
#include <mir/geometry/rectangle.h>
#include <vector>

/// GL-free geometry for the blur.
namespace miracle::blur
{

inline bool is_empty(mir::geometry::Rectangle const& rect)
{
    return rect.size.width.as_int() <= 0 || rect.size.height.as_int() <= 0;
}

/// The framebuffer-pixel bounding box of a screen-space quad transformed as
/// the window vertex shader does:
///
///   to_clip * workspace_transform * (transform * (p - center) + center)
///
/// The result and \p viewport have GL's bottom-left origin, so `top_left` is
/// the bottom-left corner on screen.
inline mir::geometry::Rectangle framebuffer_bounds(
    glm::vec2 top_left,
    glm::vec2 size,
    glm::vec2 center,
    glm::mat4 const& transform,
    glm::mat4 const& workspace_transform,
    glm::mat4 const& to_clip,
    mir::geometry::Rectangle const& viewport)
{
    glm::vec4 const c { center, 0.f, 0.f };
    glm::vec2 min { std::numeric_limits<float>::max() };
    glm::vec2 max { std::numeric_limits<float>::lowest() };
    for (auto const& corner : {
             top_left,
             top_left + glm::vec2 { size.x, 0.f    },
             top_left + glm::vec2 { 0.f,    size.y },
             top_left + size
    })
    {
        glm::vec4 const local = transform * (glm::vec4 { corner, 0.f, 1.f } - c) + c;
        glm::vec4 const clip = to_clip * workspace_transform * local;
        // Clamp w so a vertex behind the eye grows the box instead of flipping it.
        float const w = std::max(clip.w, 1e-4f);
        glm::vec2 const ndc = glm::vec2 { clip } / w;
        glm::vec2 const px {
            static_cast<float>(viewport.left().as_int()) + (ndc.x * 0.5f + 0.5f) * static_cast<float>(viewport.size.width.as_int()),
            static_cast<float>(viewport.top().as_int()) + (ndc.y * 0.5f + 0.5f) * static_cast<float>(viewport.size.height.as_int())
        };
        min = glm::min(min, px);
        max = glm::max(max, px);
    }

    // Keep a runaway projection from overflowing int.
    float constexpr limit = 1 << 24;
    min = glm::clamp(min, glm::vec2 { -limit }, glm::vec2 { limit });
    max = glm::clamp(max, glm::vec2 { -limit }, glm::vec2 { limit });

    // Round outwards, tolerating float error.
    float constexpr tolerance = 1e-3f;
    int const x0 = static_cast<int>(std::floor(min.x + tolerance));
    int const y0 = static_cast<int>(std::floor(min.y + tolerance));
    int const x1 = static_cast<int>(std::ceil(max.x - tolerance));
    int const y1 = static_cast<int>(std::ceil(max.y - tolerance));
    return {
        { x0,      y0      },
        { x1 - x0, y1 - y0 }
    };
}

/// How far, in full resolution pixels, one pixel spreads over \p passes.
/// Pass `i` reaches `1.5 * offset * 2^(i + 1)`: half a texel down, a whole texel up.
inline int reach(int passes, float offset)
{
    float total = 0.f;
    for (int i = 0; i < passes; ++i)
        total += 1.5f * offset * static_cast<float>(1 << (i + 1));
    return static_cast<int>(std::ceil(total));
}

inline mir::geometry::Rectangle pad_and_clamp(
    mir::geometry::Rectangle const& rect, int padding, mir::geometry::Rectangle const& bounds)
{
    int const x0 = std::max(rect.left().as_int() - padding, bounds.left().as_int());
    int const y0 = std::max(rect.top().as_int() - padding, bounds.top().as_int());
    int const x1 = std::min(rect.right().as_int() + padding, bounds.right().as_int());
    int const y1 = std::min(rect.bottom().as_int() + padding, bounds.bottom().as_int());
    return {
        { x0, y0 },
        { std::max(x1 - x0, 0), std::max(y1 - y0, 0) }
    };
}

inline glm::ivec2 level_size(glm::ivec2 base, int level)
{
    glm::ivec2 size = base;
    for (int i = 0; i < level; ++i)
        size = glm::max((size + 1) / 2, glm::ivec2 { 1 });
    return size;
}

/// Maps screen coordinates onto the texture coordinates of an axis-aligned quad.
struct ContentMap
{
    glm::vec2 position_min { 0.f };
    glm::vec2 texcoord_at_min { 0.f };
    glm::vec2 position_max { 1.f };
    glm::vec2 texcoord_at_max { 1.f };

    /// Extrapolates past the quad.
    [[nodiscard]] glm::vec2 texcoord_at(glm::vec2 position) const
    {
        glm::vec2 const extent = position_max - position_min;
        glm::vec2 const t {
            extent.x != 0.f ? (position.x - position_min.x) / extent.x : 0.f,
            extent.y != 0.f ? (position.y - position_min.y) / extent.y : 0.f
        };
        return texcoord_at_min + t * (texcoord_at_max - texcoord_at_min);
    }

    [[nodiscard]] glm::vec2 texcoord_lo() const { return glm::min(texcoord_at_min, texcoord_at_max); }
    [[nodiscard]] glm::vec2 texcoord_hi() const { return glm::max(texcoord_at_min, texcoord_at_max); }

    [[nodiscard]] ContentMap shifted(glm::vec2 offset) const
    {
        return { position_min + offset, texcoord_at_min, position_max + offset, texcoord_at_max };
    }
};

inline ContentMap content_map(glm::vec2 const* positions, glm::vec2 const* texcoords, int count)
{
    ContentMap map;
    if (count <= 0)
        return map;

    int lo = 0, hi = 0;
    for (int i = 1; i < count; ++i)
    {
        if (positions[i].x + positions[i].y < positions[lo].x + positions[lo].y)
            lo = i;
        if (positions[i].x + positions[i].y > positions[hi].x + positions[hi].y)
            hi = i;
    }
    map.position_min = positions[lo];
    map.texcoord_at_min = texcoords[lo];
    map.position_max = positions[hi];
    map.texcoord_at_max = texcoords[hi];
    return map;
}

inline float opacity(float alpha)
{
    return std::clamp(alpha, 0.f, 1.f);
}

inline bool is_translucent(float alpha)
{
    return alpha < 0.999f;
}

inline bool is_visible(float alpha)
{
    return alpha > 0.001f;
}

inline long long area(mir::geometry::Rectangle const& rect)
{
    return is_empty(rect)
        ? 0
        : static_cast<long long>(rect.size.width.as_int()) * rect.size.height.as_int();
}

/// Ignores empty rectangles.
inline mir::geometry::Rectangle bounding_box(std::vector<mir::geometry::Rectangle> const& rects)
{
    bool first = true;
    int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    for (auto const& rect : rects)
    {
        if (is_empty(rect))
            continue;
        if (first)
        {
            x0 = rect.left().as_int();
            y0 = rect.top().as_int();
            x1 = rect.right().as_int();
            y1 = rect.bottom().as_int();
            first = false;
            continue;
        }
        x0 = std::min(x0, rect.left().as_int());
        y0 = std::min(y0, rect.top().as_int());
        x1 = std::max(x1, rect.right().as_int());
        y1 = std::max(y1, rect.bottom().as_int());
    }
    return {
        { x0,      y0      },
        { x1 - x0, y1 - y0 }
    };
}

/// The parts of \p from that none of \p holes cover, as non-overlapping rectangles.
///
/// \param max_pieces past this many, their bounding box is returned instead
inline std::vector<mir::geometry::Rectangle> subtract(
    mir::geometry::Rectangle const& from,
    std::vector<mir::geometry::Rectangle> const& holes,
    size_t max_pieces = 16)
{
    using mir::geometry::Rectangle;

    std::vector<Rectangle> pieces;
    if (is_empty(from))
        return pieces;

    pieces.push_back(from);
    for (auto const& hole : holes)
    {
        std::vector<Rectangle> next;
        for (auto const& piece : pieces)
        {
            auto const cut = intersection_of(piece, hole);
            if (is_empty(cut))
            {
                next.push_back(piece);
                continue;
            }

            // Above, below, left and right of the cut.
            int const piece_left = piece.left().as_int();
            int const piece_top = piece.top().as_int();
            int const piece_right = piece.right().as_int();
            int const piece_bottom = piece.bottom().as_int();
            int const cut_left = cut.left().as_int();
            int const cut_top = cut.top().as_int();
            int const cut_right = cut.right().as_int();
            int const cut_bottom = cut.bottom().as_int();
            int const piece_width = piece.size.width.as_int();
            int const cut_height = cut.size.height.as_int();
            for (auto const& part : {
                     Rectangle { { piece_left, piece_top },  { piece_width, cut_top - piece_top }       },
                     Rectangle { { piece_left, cut_bottom }, { piece_width, piece_bottom - cut_bottom } },
                     Rectangle { { piece_left, cut_top },    { cut_left - piece_left, cut_height }      },
                     Rectangle { { cut_right, cut_top },     { piece_right - cut_right, cut_height }    }
            })
            {
                if (!is_empty(part))
                    next.push_back(part);
            }
        }
        pieces = std::move(next);
        if (pieces.empty())
            return pieces;
    }

    if (pieces.size() > max_pieces)
        return { bounding_box(pieces) };
    return pieces;
}

/// Whether \p regions must be blurred as one over their bounding box: when
/// they overlap (else one would blur the other's result again), or when that
/// covers no more pixels than blurring them apart.
inline bool must_merge(std::vector<mir::geometry::Rectangle> const& regions)
{
    long long total = 0;
    for (size_t i = 0; i < regions.size(); ++i)
    {
        total += area(regions[i]);
        for (size_t j = i + 1; j < regions.size(); ++j)
        {
            if (!is_empty(intersection_of(regions[i], regions[j])))
                return true;
        }
    }
    return total >= area(bounding_box(regions));
}

}

#endif // MIRACLE_WM_BLUR_MATH_H
