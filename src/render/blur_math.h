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

/// Pure geometry used by the blur, kept free of GL so that it can be tested.
namespace miracle::blur
{

/// Whether \p rect covers no pixels at all.
inline bool is_empty(mir::geometry::Rectangle const& rect)
{
    return rect.size.width.as_int() <= 0 || rect.size.height.as_int() <= 0;
}

/// The bounding box, in framebuffer pixels, of the screen-space quad at
/// \p top_left with \p size once it has gone through the same transforms that
/// the window vertex shader applies:
///
///   to_clip * workspace_transform * (transform * (p - center) + center)
///
/// The returned rectangle, like \p viewport, is in framebuffer pixels with its
/// origin at the bottom left as GL has it (the space of `gl_FragCoord`,
/// `glViewport` and `glBlitFramebuffer`), so its `top_left` is the corner with
/// the smallest coordinates, which is its bottom left on screen.
///
/// \param to_clip `display_transform * screen_to_gl_coords`
/// \param viewport the GL viewport that clip space is mapped onto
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
        // A vertex behind the eye has no meaningful projection; clamping w keeps
        // it from flipping across the screen and only ever grows the box.
        float const w = std::max(clip.w, 1e-4f);
        glm::vec2 const ndc = glm::vec2 { clip } / w;
        glm::vec2 const px {
            static_cast<float>(viewport.left().as_int()) + (ndc.x * 0.5f + 0.5f) * static_cast<float>(viewport.size.width.as_int()),
            static_cast<float>(viewport.top().as_int()) + (ndc.y * 0.5f + 0.5f) * static_cast<float>(viewport.size.height.as_int())
        };
        min = glm::min(min, px);
        max = glm::max(max, px);
    }

    // Keep the box from overflowing int when a projection runs away.
    float constexpr limit = 1 << 24;
    min = glm::clamp(min, glm::vec2 { -limit }, glm::vec2 { limit });
    max = glm::clamp(max, glm::vec2 { -limit }, glm::vec2 { limit });

    // Round outwards, but forgive the float error of the projection so that a
    // box on whole pixels does not grow by one.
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

/// How far, in full resolution pixels, the colour of one pixel spreads with
/// \p passes dual-kawase passes taken \p offset apart.
///
/// Each downsample pass samples half a texel times \p offset away at its own
/// resolution and each upsample pass a whole texel, so pass `i` (counting from
/// zero) reaches `1.5 * offset * 2^(i + 1)` full resolution pixels.
inline int reach(int passes, float offset)
{
    float total = 0.f;
    for (int i = 0; i < passes; ++i)
        total += 1.5f * offset * static_cast<float>(1 << (i + 1));
    return static_cast<int>(std::ceil(total));
}

/// Grows \p rect by \p padding on every side, then clips it to \p bounds.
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

/// The size of the texture at mip-like \p level of a blur whose full
/// resolution region is \p base: halved per level, rounded up, never below 1.
inline glm::ivec2 level_size(glm::ivec2 base, int level)
{
    glm::ivec2 size = base;
    for (int i = 0; i < level; ++i)
        size = glm::max((size + 1) / 2, glm::ivec2 { 1 });
    return size;
}

/// Maps screen coordinates onto the texture coordinates of a window's buffer,
/// as the axis-aligned quad that the window is drawn with does.
struct ContentMap
{
    /// The corner of the quad with the smallest screen coordinates, and the
    /// texture coordinates drawn there.
    glm::vec2 position_min { 0.f };
    glm::vec2 texcoord_at_min { 0.f };
    /// The opposite corner of the quad, and the texture coordinates drawn there.
    glm::vec2 position_max { 1.f };
    glm::vec2 texcoord_at_max { 1.f };

    /// The texture coordinate drawn at \p position, extrapolated past the quad.
    [[nodiscard]] glm::vec2 texcoord_at(glm::vec2 position) const
    {
        glm::vec2 const extent = position_max - position_min;
        glm::vec2 const t {
            extent.x != 0.f ? (position.x - position_min.x) / extent.x : 0.f,
            extent.y != 0.f ? (position.y - position_min.y) / extent.y : 0.f
        };
        return texcoord_at_min + t * (texcoord_at_max - texcoord_at_min);
    }

    /// The smallest and largest texture coordinates that the quad draws;
    /// anything outside of them is not part of the window's content.
    [[nodiscard]] glm::vec2 texcoord_lo() const { return glm::min(texcoord_at_min, texcoord_at_max); }
    [[nodiscard]] glm::vec2 texcoord_hi() const { return glm::max(texcoord_at_min, texcoord_at_max); }

    /// Moves the quad by \p offset in screen coordinates.
    [[nodiscard]] ContentMap shifted(glm::vec2 offset) const
    {
        return { position_min + offset, texcoord_at_min, position_max + offset, texcoord_at_max };
    }
};

/// The [ContentMap] of the axis-aligned quad with the \p count vertices at
/// \p positions, drawing \p texcoords.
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

/// How strongly the blur is drawn behind a window drawn with \p alpha.
///
/// The blur follows the window's alpha, so that a window fading out does not
/// leave a blurred rectangle behind it.
inline float opacity(float alpha)
{
    return std::clamp(alpha, 0.f, 1.f);
}

/// Whether a window drawn with \p alpha is see-through as a whole, so that
/// everything behind it is blurred whatever its content.
inline bool is_translucent(float alpha)
{
    return alpha < 0.999f;
}

/// Whether a window drawn with \p alpha can be seen at all.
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

/// The smallest rectangle that holds every non-empty rectangle of \p rects.
///
/// Unlike [mir::geometry::Rectangles::bounding_rectangle], this works on the
/// scratch vectors of the blur directly, with no copy.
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
/// Used to find where a window's content is see-through: \p from is the window
/// and \p holes is the opaque region that its client declared.
///
/// \param max_pieces past this many pieces, their bounding box is returned
///        instead, so that a ragged opaque region cannot cost a pass per pixel.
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

            // Whatever of the piece lies above, below, left and right of the cut.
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

/// Whether the padded regions \p regions must be blurred as one, over their
/// bounding box, and not one by one.
///
/// Each region is blurred from what the framebuffer holds when its turn comes,
/// so a region whose margin reaches into another would blur that one's already
/// blurred result a second time. Regions that overlap are therefore always
/// merged, as are regions that would cover more pixels apart than together.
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
