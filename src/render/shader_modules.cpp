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

#include "shader_modules.h"

using namespace miracle;
using namespace miracle::shader_modules;

namespace
{
/// What every stage of every program starts with.
///
/// Every stage uses the same default precision. A uniform that is shared by
/// two stages must have the same precision in both for the program to link.
constexpr std::string_view version = "#version 320 es\n";

constexpr std::string_view frame_block = R"(
precision highp float;

// Set once per frame. See FrameUniforms.
layout(std140, binding = 0) uniform Frame
{
    // Takes a position in screen pixels to clip space.
    mat4 u_world_to_clip;
    // Seconds since the compositor started.
    float u_time;
    // Seconds since local midnight.
    float u_time_of_day;
};
)";

/// What is handed from one stage to the next. Every stage declares the same
/// block, so a geometry stage can sit between the other two or be left out.
constexpr std::string_view varyings = R"(Varyings
{
    // The texture coordinate, which is [0, 1] across what is drawn.
    vec2 uv;
    // [0, 1] across the window, with (0, 0) at its top left.
    vec2 local;
    // The position in screen pixels.
    vec4 world;
})";

constexpr std::string_view window_place = R"(
layout(location = 0) in vec3 a_position;
layout(location = 1) in vec2 a_uv;

uniform mat4 u_transform;
uniform mat4 u_workspace_transform;
uniform vec2 u_center;
uniform vec4 u_window_rect;

void main()
{
    vec4 pivot = vec4(u_center, 0.0, 0.0);
    vec4 transformed = (u_transform * (vec4(a_position, 1.0) - pivot)) + pivot;

    v.uv = a_uv;
    v.local = (a_position.xy - u_window_rect.xy) / u_window_rect.zw;
    v.world = u_workspace_transform * transformed;
    gl_Position = u_world_to_clip * v.world;
}
)";

constexpr std::string_view border_place = R"(
layout(location = 0) in vec3 a_position;
layout(location = 1) in vec2 a_uv;

uniform mat4 u_border_transform;
uniform mat4 u_transform;
uniform mat4 u_workspace_transform;
uniform vec2 u_center;
uniform vec4 u_window_rect;

void main()
{
    // First, the unit quad is scaled up and moved to where the border is. Its
    // origin is shifted from its center (0, 0) to its corner (-0.5, -0.5)
    // beforehand, so that the quad maps onto exactly the border's rectangle.
    vec4 corner = vec4(-0.5, -0.5, 0.0, 0.0);
    vec4 placed = u_border_transform * (vec4(a_position, 1.0) - corner);

    // Afterwards, the border is transformed just as its window is.
    vec4 pivot = vec4(u_center, 0.0, 0.0);
    vec4 transformed = (u_transform * (placed - pivot)) + pivot;

    v.uv = a_uv;
    v.local = (placed.xy - u_window_rect.xy) / u_window_rect.zw;
    v.world = u_workspace_transform * transformed;
    gl_Position = u_world_to_clip * v.world;
}
)";

constexpr std::string_view fullscreen_place = R"(
void main()
{
    // A single right-angle triangle that covers the whole target. The
    // coordinates span twice the visible range, just as the triangle does.
    vec2 corner = vec2(float((gl_VertexID << 1) & 2), float(gl_VertexID & 2));

    v.uv = corner;
    v.local = corner;
    v.world = vec4(0.0);
    gl_Position = vec4(corner * 2.0 - 1.0, 0.0, 1.0);
}
)";

constexpr std::string_view geometry_interface = R"(
uniform vec4 u_window_rect;

/// Emits a vertex at a position in screen pixels.
void emit(vec4 world, vec2 uv, vec2 local)
{
    v.uv = uv;
    v.local = local;
    v.world = world;
    gl_Position = u_world_to_clip * world;
    EmitVertex();
}
)";

constexpr std::string_view fragment_interface = R"(
// The size of the whole of what is drawn, in pixels.
uniform vec2 u_size;
uniform float u_alpha;
uniform float u_corner_radius;
uniform vec4 u_border_color;
uniform float u_border_width;

// Map a texture coordinate onto the part of a texture that is to be read:
// xy is a scale and zw an offset.
uniform vec4 u_src_uv;
uniform vec4 u_original_uv;

out vec4 frag_color;
)";

constexpr std::string_view client_sampling = R"(
vec4 src(vec2 uv)
{
    return sample_to_rgba(uv * u_src_uv.xy + u_src_uv.zw);
}

vec4 original(vec2 uv)
{
    return sample_to_rgba(uv * u_original_uv.xy + u_original_uv.zw);
}
)";

constexpr std::string_view chained_client_sampling = R"(
uniform sampler2D u_src;

vec4 src(vec2 uv)
{
    return texture(u_src, uv * u_src_uv.xy + u_src_uv.zw);
}

vec4 original(vec2 uv)
{
    return sample_to_rgba(uv * u_original_uv.xy + u_original_uv.zw);
}
)";

constexpr std::string_view texture_sampling = R"(
uniform sampler2D u_src;
uniform sampler2D u_original;

vec4 src(vec2 uv)
{
    return texture(u_src, uv * u_src_uv.xy + u_src_uv.zw);
}

vec4 original(vec2 uv)
{
    return texture(u_original, uv * u_original_uv.xy + u_original_uv.zw);
}
)";

constexpr std::string_view identity_effect = R"(
vec4 effect(vec2 uv)
{
    return src(uv);
}
)";

constexpr std::string_view border_color = R"(
vec4 effect(vec2 uv)
{
    return u_border_color;
}
)";

constexpr std::string_view rounded_rect_sdf = R"(
float rounded_rect_sdf(vec2 p, vec2 size, float r)
{
    vec2 half_size = size * 0.5;
    vec2 d = abs(p - half_size) - (half_size - vec2(r));
    return length(max(d, 0.0)) + min(max(d.x, d.y), 0.0) - r;
}
)";

constexpr std::string_view no_shape = R"(
float coverage(vec2 uv)
{
    return 1.0;
}
)";

constexpr std::string_view rounded_rect_shape = R"(
float coverage(vec2 uv)
{
    float sdf = rounded_rect_sdf(uv * u_size, u_size, u_corner_radius);
    return 1.0 - smoothstep(0.0, 1.0, sdf);
}
)";

constexpr std::string_view border_ring_shape = R"(
float coverage(vec2 uv)
{
    vec2 p = uv * u_size;
    float outer = rounded_rect_sdf(p, u_size, u_corner_radius);

    vec2 inner_size = u_size - vec2(u_border_width * 2.0);
    float inner_radius = max(u_corner_radius - u_border_width, 0.0);
    float inner = rounded_rect_sdf(p - vec2(u_border_width), inner_size, inner_radius);

    return smoothstep(0.5, -0.5, outer) * (1.0 - smoothstep(0.5, -0.5, inner));
}
)";

constexpr std::string_view premultiplied_output = R"(
void main()
{
    vec4 color = u_alpha * coverage(v.uv) * effect(v.uv);
    if (color.a < 0.01)
        discard;

    frag_color = color;
}
)";

constexpr std::string_view raw_output = R"(
void main()
{
    frag_color = effect(v.uv);
}
)";

/// Client samplers ask for the GLSL ES 1.00 form of the external image
/// extension, which is not what a GLSL ES 3.x shader needs.
std::string adapt_extension(std::string_view extension)
{
    std::string result { extension };
    constexpr std::string_view es2_extension = "GL_OES_EGL_image_external ";
    constexpr std::string_view es3_extension = "GL_OES_EGL_image_external_essl3 ";
    for (auto pos = result.find(es2_extension); pos != std::string::npos;
        pos = result.find(es2_extension, pos + es3_extension.size()))
        result.replace(pos, es2_extension.size(), es3_extension);
    return result;
}

std::string block(std::string_view qualifier, std::string_view instance)
{
    std::string result { qualifier };
    result += ' ';
    result += varyings;
    result += ' ';
    result += instance;
    result += ";\n";
    return result;
}
}

std::string_view shader_modules::border_color_effect()
{
    return border_color;
}

std::string shader_modules::vertex_source(Place place)
{
    std::string src { version };
    src += frame_block;
    src += block("out", "v");

    switch (place)
    {
    case Place::window:
        src += window_place;
        break;
    case Place::border:
        src += border_place;
        break;
    case Place::fullscreen:
        src += fullscreen_place;
        break;
    }
    return src;
}

std::string shader_modules::geometry_source(std::string_view body)
{
    std::string src { version };
    src += frame_block;
    src += block("in", "v_in[]");
    src += block("out", "v");
    src += geometry_interface;
    src += "\n#line 1\n";
    src += body;
    src += '\n';
    return src;
}

std::string shader_modules::fragment_source(FragmentSpec const& spec)
{
    bool const samples_client = spec.sampling == Sampling::client
        || spec.sampling == Sampling::chained_client;

    // Extensions have to be asked for before anything else is declared.
    std::string src { version };
    if (samples_client)
        src += adapt_extension(spec.client_extension);
    src += frame_block;
    src += block("in", "v");
    src += fragment_interface;

    // Slot: sample
    if (samples_client)
    {
        // Client samplers are written for GLSL ES 1.00.
        src += "\n#define texture2D texture\n";
        src += spec.client_sampler;
        // The sampler may have chosen a default precision of its own.
        src += "\nprecision highp float;\n";
    }

    switch (spec.sampling)
    {
    case Sampling::none:
        break;
    case Sampling::client:
        src += client_sampling;
        break;
    case Sampling::chained_client:
        src += chained_client_sampling;
        break;
    case Sampling::textures:
        src += texture_sampling;
        break;
    }

    // Slot: effect
    if (spec.effect.empty())
        src += identity_effect;
    else
    {
        src += "\n#line 1\n";
        src += spec.effect;
        src += '\n';
    }

    // Slot: shape
    switch (spec.shape)
    {
    case Shape::none:
        src += no_shape;
        break;
    case Shape::rounded_rect:
        src += rounded_rect_sdf;
        src += rounded_rect_shape;
        break;
    case Shape::border_ring:
        src += rounded_rect_sdf;
        src += border_ring_shape;
        break;
    }

    // Slot: output
    switch (spec.output)
    {
    case Output::premultiplied:
        src += premultiplied_output;
        break;
    case Output::raw:
        src += raw_output;
        break;
    }
    return src;
}
