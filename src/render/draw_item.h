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

#ifndef MIRACLE_WM_DRAW_ITEM_H
#define MIRACLE_WM_DRAW_ITEM_H

#include "shader_uniform.h"
#include "tessellation_helpers.h"

#include <cstdint>
#include <glm/glm.hpp>
#include <mir/geometry/rectangle.h>
#include <mir/geometry/rectangles.h>
#include <optional>
#include <vector>

namespace mir::graphics
{
class Renderable;
}

namespace miracle
{
/// How a surface is blended with what is already drawn beneath it.
enum class BlendMode
{
    /// The surface replaces what is beneath it.
    opaque,
    /// The surface has an alpha channel with premultiplied color.
    premultiplied,
    /// The surface has no meaningful alpha channel, but is translucent as a whole.
    constant_alpha
};

/// What the content and the border of a window have in common.
struct WindowParams
{
    /// The area that the window is drawn in, in screen pixels. A geometry
    /// shader sees positions relative to this, so that the content and the
    /// border share one coordinate space.
    mir::geometry::Rectangle window_rect;
    glm::mat4 workspace_transform { 1.f };
    /// The geometry shader that deforms the window, if any.
    std::optional<uint8_t> geometry_shader_id;
    /// Plugin-owned uniforms handed to every program that draws the window. Never null.
    std::vector<ShaderUniform> const* uniforms = nullptr;
    float alpha = 1.f;
};

/// The border drawn around a window.
struct BorderItem
{
    /// The outer edge of the border, in screen pixels.
    mir::geometry::Rectangle rect;
    /// Applied about the center of [rect].
    glm::mat4 transform { 1.f };
    glm::vec4 color { 0.f };
    float radius = 0.f;
    float width = 0.f;
};

/// Asks for what is already drawn behind a renderable to be blurred before
/// the renderable is drawn over it. See [BlurPass].
struct BlurItem
{
    /// The parts of the renderable that its client declared opaque, in screen
    /// pixels, which are not blurred behind. With std::nullopt, all of it is.
    std::optional<mir::geometry::Rectangles> opaque_region;
};

/// A single renderable, with every decision about how it is drawn already made.
///
/// This is the output of the [DrawItemResolver] and the input of the render
/// passes. Nothing in it needs to be interpreted: a pass draws what it says.
struct DrawItem
{
    mir::graphics::Renderable const* renderable = nullptr;
    WindowParams window;

    /// The part of the renderable that is visible, in screen pixels. Anything
    /// outside of it is cut away.
    std::optional<mir::geometry::Rectangle> clip;
    /// When set, the buffer is stretched to fill this rectangle instead of
    /// being drawn at the renderable's screen position.
    std::optional<mir::gl::RectF> dest;

    /// Applied about [pivot].
    glm::mat4 transform { 1.f };
    glm::vec2 pivot { 0.f };

    /// The size of the whole of what is drawn, before clipping. The rounded
    /// corners are worked out against this.
    glm::vec2 shape_size { 0.f };
    float corner_radius = 0.f;

    BlendMode blend = BlendMode::premultiplied;

    /// The custom shader that the content is drawn with, if any.
    std::optional<uint8_t> shader_id;

    /// Set when the backdrop of the renderable is blurred, straight before it
    /// is drawn.
    std::optional<BlurItem> blur;
    /// Set on the first renderable of a window that has a border, which is
    /// drawn straight after it.
    std::optional<BorderItem> border;
};
}

#endif // MIRACLE_WM_DRAW_ITEM_H
