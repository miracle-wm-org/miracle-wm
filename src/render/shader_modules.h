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

#ifndef MIRACLE_WM_SHADER_MODULES_H
#define MIRACLE_WM_SHADER_MODULES_H

#include <string>
#include <string_view>

/// The GLSL that every program of the renderer is put together from.
///
/// A program is a fixed set of slots, each filled by one module:
///
/// | Slot     | Stage    | Provides                                   |
/// |----------|----------|--------------------------------------------|
/// | place    | vertex   | where a vertex lands: [Place]              |
/// | deform   | geometry | optional, written by a plugin              |
/// | sample   | fragment | `src(uv)` and `original(uv)`: [Sampling]   |
/// | effect   | fragment | `vec4 effect(vec2 uv)`, the color to draw  |
/// | shape    | fragment | `float coverage(vec2 uv)`: [Shape]         |
/// | output   | fragment | what is written to the target: [Output]    |
///
/// Everything is written in GLSL ES 3.20. Nothing in here touches GL: the
/// functions only build source text, so they can be checked offline.
namespace miracle::shader_modules
{
/// Attribute locations of the [Place::window] and [Place::border] modules.
constexpr unsigned int position_location = 0;
constexpr unsigned int uv_location = 1;

/// The binding point of the `Frame` uniform block. See [FrameUniforms].
constexpr unsigned int frame_binding = 0;

/// The texture units of the `u_src` and `u_original` samplers. These are
/// well clear of the units that a client buffer binds its planes to, which
/// start at 0.
constexpr int src_texture_unit = 8;
constexpr int original_texture_unit = 9;

/// The uniforms of the modules. A program only has those of its own modules.
namespace uniforms
{
    constexpr char const* transform = "u_transform";
    constexpr char const* workspace_transform = "u_workspace_transform";
    constexpr char const* center = "u_center";
    constexpr char const* window_rect = "u_window_rect";
    constexpr char const* border_transform = "u_border_transform";
    constexpr char const* src = "u_src";
    constexpr char const* original = "u_original";
    constexpr char const* src_uv = "u_src_uv";
    constexpr char const* original_uv = "u_original_uv";
    constexpr char const* size = "u_size";
    constexpr char const* alpha = "u_alpha";
    constexpr char const* corner_radius = "u_corner_radius";
    constexpr char const* border_color = "u_border_color";
    constexpr char const* border_width = "u_border_width";
}

/// Where the vertices of a draw land.
enum class Place
{
    /// A quad in screen pixels, transformed about `u_center`.
    window,
    /// A unit quad that `u_border_transform` scales up to the border of a
    /// window, which is then transformed like the window is.
    border,
    /// A single triangle that covers the whole target. It needs no attributes.
    fullscreen
};

/// What `src(uv)` and `original(uv)` read.
enum class Sampling
{
    /// Nothing is sampled. Neither function exists.
    none,
    /// Both read a client buffer, through the sampler that Mir provides for it.
    client,
    /// `src` reads the `u_src` texture, the output of an earlier pass, and
    /// `original` reads a client buffer.
    chained_client,
    /// `src` reads the `u_src` texture and `original` the `u_original` texture.
    textures
};

/// How much of each fragment is covered by what is being drawn.
enum class Shape
{
    /// Everything.
    none,
    /// A rectangle of `u_size` pixels with corners of `u_corner_radius`.
    rounded_rect,
    /// The outermost `u_border_width` pixels of [rounded_rect].
    border_ring
};

/// What a fragment writes.
enum class Output
{
    /// The effect, scaled by `u_alpha` and the coverage. Fragments that end up
    /// invisible are discarded.
    premultiplied,
    /// The effect, as is.
    raw
};

struct FragmentSpec
{
    Sampling sampling = Sampling::none;

    /// The sampler that Mir provides for a client buffer: its `#extension`
    /// lines, and the code that defines `sample_to_rgba`. Both are written
    /// for GLSL ES 1.00 and adapted. Unused unless a client buffer is sampled.
    std::string_view client_extension;
    std::string_view client_sampler;

    /// Defines `vec4 effect(vec2 uv)`. When empty, the effect is `src(uv)`.
    std::string_view effect;

    Shape shape = Shape::none;
    Output output = Output::raw;
};

/// An effect that is the color of a border, `u_border_color`.
std::string_view border_color_effect();

std::string vertex_source(Place place);

/// \param body the part of the geometry shader that a plugin writes: its
///        layout qualifiers and its `main`
std::string geometry_source(std::string_view body);

std::string fragment_source(FragmentSpec const& spec);
}

#endif // MIRACLE_WM_SHADER_MODULES_H
