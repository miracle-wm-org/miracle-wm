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

#define MIR_LOG_COMPONENT "blur"

#include "blur.h"

#include <GLES3/gl3.h>
#include <initializer_list>
#include <glm/gtc/type_ptr.hpp>
#include <mir/log.h>
#include <stdexcept>
#include <string>

using namespace miracle;

// Geometry shaders are core in OpenGL ES 3.2, but the GLES3 headers used here
// do not define the enum.
#ifndef GL_GEOMETRY_SHADER
#define GL_GEOMETRY_SHADER 0x8DD9
#endif

namespace
{
/// Draws a full-screen triangle; the pass programs only ever cover their target.
GLchar const* const pass_vertex_src = R"(
attribute vec2 position;
attribute vec2 texcoord;
varying vec2 v_texcoord;
void main() {
    gl_Position = vec4(position, 0.0, 1.0);
    v_texcoord = texcoord;
}
)";

GLchar const* const pass_fragment_header = R"(
#ifdef GL_FRAGMENT_PRECISION_HIGH
precision highp float;
#else
precision mediump float;
#endif

uniform sampler2D tex;
/// Half of one texel of [tex], in texture coordinates.
uniform vec2 halfpixel;
uniform float offset;
/// The texture coordinate of the center of the last valid texel; [tex] may be
/// larger than the region that holds this frame's backdrop.
uniform vec2 uv_max;
varying vec2 v_texcoord;

vec4 sample_at(vec2 uv) {
    return texture2D(tex, clamp(uv, halfpixel, uv_max));
}
)";

/// The dual-kawase downsample: the center and the four diagonal neighbours.
GLchar const* const down_fragment_body = R"(
void main() {
    vec2 uv = v_texcoord;
    vec2 o = halfpixel * offset;
    vec4 sum = sample_at(uv) * 4.0;
    sum += sample_at(uv - o);
    sum += sample_at(uv + o);
    sum += sample_at(uv + vec2(o.x, -o.y));
    sum += sample_at(uv - vec2(o.x, -o.y));
    gl_FragColor = sum / 8.0;
}
)";

/// The dual-kawase upsample: a ring of eight samples, the diagonals weighted double.
GLchar const* const up_fragment_body = R"(
void main() {
    vec2 uv = v_texcoord;
    vec2 o = halfpixel * offset;
    vec4 sum = sample_at(uv + vec2(-o.x * 2.0, 0.0));
    sum += sample_at(uv + vec2(-o.x, o.y)) * 2.0;
    sum += sample_at(uv + vec2(0.0, o.y * 2.0));
    sum += sample_at(uv + vec2(o.x, o.y)) * 2.0;
    sum += sample_at(uv + vec2(o.x * 2.0, 0.0));
    sum += sample_at(uv + vec2(o.x, -o.y)) * 2.0;
    sum += sample_at(uv + vec2(0.0, -o.y * 2.0));
    sum += sample_at(uv + vec2(-o.x, -o.y)) * 2.0;
    gl_FragColor = sum / 12.0;
}
)";

/// The same transforms as the window vertex shader, so that the blur lands
/// exactly beneath the window however it is animated.
GLchar const* const composite_vertex_src = R"(
attribute vec3 position;
attribute vec2 texcoord;

uniform mat4 screen_to_gl_coords;
uniform mat4 display_transform;
uniform mat4 workspace_transform;
uniform mat4 transform;
uniform vec2 center;

varying vec2 v_texcoord;

void main() {
    vec4 p = vec4(center, 0.0, 0.0);
    vec4 transformed = (transform * (vec4(position, 1.0) - p)) + p;
    gl_Position = display_transform * screen_to_gl_coords * workspace_transform * transformed;
    v_texcoord = texcoord;
}
)";

/// The vertex stage in front of a window's geometry shader: the same as the one
/// that the window's content is drawn with, so that the shader deforms the blur
/// as it deforms the content. It stops at screen pixels; the geometry stage
/// projects.
GLchar const* const geometry_composite_vertex_src = R"(#version 320 es
precision highp float;

in vec3 position;
in vec2 texcoord;

uniform mat4 workspace_transform;
uniform mat4 transform;
uniform vec2 center;
uniform vec4 u_window_rect;

out vec2 v_texcoord;
out vec2 v_local;
out vec4 v_world;

void main() {
   vec4 p = vec4(center, 0.0, 0.0);
   vec4 transformed = (transform * (vec4(position, 1.0) - p)) + p;
   v_world = workspace_transform * transformed;
   v_local = (position.xy - u_window_rect.xy) / u_window_rect.zw;
   v_texcoord = texcoord;
   gl_Position = v_world;
}
)";

/// Stands in for the window's sampler when its content is not read.
GLchar const* const opaque_sample_fragment = R"(
vec4 sample_to_rgba(in vec2 texcoord) {
    return vec4(1.0);
}
)";

/// Builds the composite fragment shader around the `sample_to_rgba` sampler
/// that the window's content is drawn with, so that it can read the content's
/// alpha whatever the format of its buffer.
///
/// With \p with_geometry_stage it is written in GLSL ES 3.20 and reads the
/// texcoord that the geometry stage emits. Samplers are written for GLSL ES 1.00,
/// so `texture2D` and the external image extension are mapped to their 3.20 forms,
/// as the window's own programs do.
std::string build_composite_fragment_src(
    std::string const& extension_fragment,
    std::string const& sample_fragment,
    bool with_geometry_stage)
{
    std::string src;
    if (with_geometry_stage)
    {
        src += "#version 320 es\n"
               "#define texture2D texture\n";
        std::string extension = extension_fragment;
        std::string const es2_extension = "GL_OES_EGL_image_external ";
        if (auto const pos = extension.find(es2_extension); pos != std::string::npos)
            extension.replace(pos, es2_extension.size(), "GL_OES_EGL_image_external_essl3 ");
        src += extension;
    }
    else
        src += extension_fragment;

    src += R"(
#ifdef GL_FRAGMENT_PRECISION_HIGH
precision highp float;
#else
precision mediump float;
#endif

)";
    src += sample_fragment;
    src += with_geometry_stage
        ? "\nin vec2 g_texcoord;\n"
          "#define v_texcoord g_texcoord\n"
          "out vec4 out_color;\n"
        : "\nvarying vec2 v_texcoord;\n"
          "#define out_color gl_FragColor\n";
    src += R"(
uniform sampler2D blur_tex;
uniform vec2 surfaceSize;
uniform float cornerRadius;
uniform float opacity;
/// Where, in framebuffer pixels, the blurred region starts.
uniform vec2 regionOrigin;
/// The allocated size of [blur_tex], in pixels.
uniform vec2 blurTextureSize;
uniform vec2 uv_max;
uniform float noise;
uniform float brightness;
uniform float saturation;
/// Maps [v_texcoord], which runs across the window, onto the content's texture.
uniform vec2 content_origin;
uniform vec2 content_extent;
/// The texture coordinates of the window's content that are drawn.
uniform vec2 content_lo;
uniform vec2 content_hi;
/// Whether the content's buffer has an alpha channel worth reading.
uniform float content_has_alpha;

float roundedRectSDF(vec2 p, vec2 size, float r) {
    vec2 halfSize = size * 0.5;
    vec2 d = abs(p - halfSize) - (halfSize - vec2(r));
    return length(max(d, 0.0)) + min(max(d.x, d.y), 0.0) - r;
}

float hash(vec2 p) {
    return fract(sin(dot(p, vec2(12.9898, 78.233))) * 43758.5453);
}

void main() {
    // Nothing of the window is drawn outside of its content, or where its
    // content is entirely transparent, so there is nothing to blur behind.
    vec2 content_uv = content_origin + v_texcoord * content_extent;
    if (any(lessThan(content_uv, content_lo)) || any(greaterThan(content_uv, content_hi)))
        discard;
    if (content_has_alpha > 0.5 && sample_to_rgba(content_uv).a <= 0.0)
        discard;

    float sdf = roundedRectSDF(v_texcoord * surfaceSize, surfaceSize, cornerRadius);
    float a = opacity * (1.0 - smoothstep(-0.5, 0.5, sdf));
    if (a < 0.001)
        discard;

    // The blurred texture holds the framebuffer region 1:1, so the fragment's
    // own position finds its backdrop however the output is rotated and the
    // window deformed.
    vec2 halfpixel = vec2(0.5) / blurTextureSize;
    vec2 uv = clamp((gl_FragCoord.xy - regionOrigin) / blurTextureSize, halfpixel, uv_max);
    vec3 color = texture2D(blur_tex, uv).rgb;

    float luma = dot(color, vec3(0.2126, 0.7152, 0.0722));
    color = mix(vec3(luma), color, saturation) * brightness;
    color += (hash(gl_FragCoord.xy) - 0.5) * noise;

    out_color = vec4(clamp(color, 0.0, 1.0) * a, a);
}
)";
    return src;
}

/// The texture unit that the blurred backdrop is bound to, clear of the units
/// that a multi-planar content buffer binds from zero up.
GLint constexpr blur_texture_unit = 7;

GLuint compile_shader(GLenum type, std::string const& src)
{
    GLuint const id = glCreateShader(type);
    if (!id)
        throw std::runtime_error("Failed to create blur shader");

    auto const* const source = src.c_str();
    glShaderSource(id, 1, &source, nullptr);
    glCompileShader(id);
    GLint ok = 0;
    glGetShaderiv(id, GL_COMPILE_STATUS, &ok);
    if (!ok)
    {
        GLchar log[1024] = "(No log info)";
        glGetShaderInfoLog(id, sizeof log, nullptr, log);
        glDeleteShader(id);
        throw std::runtime_error(std::string("Blur shader failed to compile: ") + log);
    }
    return id;
}

/// Links \p shaders into a program. The shaders in \p owned are flagged for
/// deletion, so that they go when the program does.
GLuint link_program(std::initializer_list<GLuint> shaders, std::initializer_list<GLuint> owned)
{
    GLuint const id = glCreateProgram();
    for (auto const shader : shaders)
        glAttachShader(id, shader);
    glLinkProgram(id);
    for (auto const shader : owned)
        glDeleteShader(shader);
    GLint ok = 0;
    glGetProgramiv(id, GL_LINK_STATUS, &ok);
    if (!ok)
    {
        GLchar log[1024] = "(No log info)";
        glGetProgramInfoLog(id, sizeof log, nullptr, log);
        glDeleteProgram(id);
        throw std::runtime_error(std::string("Blur program failed to link: ") + log);
    }
    return id;
}

GLuint link_program(GLuint vertex, GLuint fragment)
{
    return link_program({ vertex, fragment }, { fragment });
}

glm::vec2 uv_max_of(glm::ivec2 valid, glm::ivec2 allocated)
{
    return (glm::vec2 { valid } - 0.5f) / glm::vec2 { allocated };
}
}

void Blur::Target::ensure(glm::ivec2 size)
{
    if (size.x <= allocated.x && size.y <= allocated.y && texture)
        return;

    destroy();
    allocated = glm::max(size, allocated);

    glGenTextures(1, &texture);
    glBindTexture(GL_TEXTURE_2D, texture);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, allocated.x, allocated.y, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    // Linear filtering is what lets every kawase sample average four texels.
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

    glGenFramebuffers(1, &framebuffer);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, framebuffer);
    glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, texture, 0);
}

void Blur::Target::destroy()
{
    if (framebuffer)
        glDeleteFramebuffers(1, &framebuffer);
    if (texture)
        glDeleteTextures(1, &texture);
    framebuffer = 0;
    texture = 0;
}

void Blur::PassProgram::link(GLuint vertex, GLuint fragment)
{
    id = link_program(vertex, fragment);
    position_attr = glGetAttribLocation(id, "position");
    texcoord_attr = glGetAttribLocation(id, "texcoord");
    tex_uniform = glGetUniformLocation(id, "tex");
    halfpixel_uniform = glGetUniformLocation(id, "halfpixel");
    offset_uniform = glGetUniformLocation(id, "offset");
    uv_max_uniform = glGetUniformLocation(id, "uv_max");
}

void Blur::CompositeProgram::adopt(GLuint program, bool reads)
{
    id = program;
    reads_content = reads;
    position_attr = glGetAttribLocation(id, "position");
    texcoord_attr = glGetAttribLocation(id, "texcoord");
    screen_to_gl_coords_uniform = glGetUniformLocation(id, "screen_to_gl_coords");
    display_transform_uniform = glGetUniformLocation(id, "display_transform");
    workspace_transform_uniform = glGetUniformLocation(id, "workspace_transform");
    transform_uniform = glGetUniformLocation(id, "transform");
    center_uniform = glGetUniformLocation(id, "center");
    surface_size_uniform = glGetUniformLocation(id, "surfaceSize");
    corner_radius_uniform = glGetUniformLocation(id, "cornerRadius");
    opacity_uniform = glGetUniformLocation(id, "opacity");
    region_origin_uniform = glGetUniformLocation(id, "regionOrigin");
    texture_size_uniform = glGetUniformLocation(id, "blurTextureSize");
    uv_max_uniform = glGetUniformLocation(id, "uv_max");
    noise_uniform = glGetUniformLocation(id, "noise");
    brightness_uniform = glGetUniformLocation(id, "brightness");
    saturation_uniform = glGetUniformLocation(id, "saturation");
    content_origin_uniform = glGetUniformLocation(id, "content_origin");
    content_extent_uniform = glGetUniformLocation(id, "content_extent");
    content_lo_uniform = glGetUniformLocation(id, "content_lo");
    content_hi_uniform = glGetUniformLocation(id, "content_hi");
    content_has_alpha_uniform = glGetUniformLocation(id, "content_has_alpha");
    world_to_clip_uniform = glGetUniformLocation(id, "u_world_to_clip");
    window_rect_uniform = glGetUniformLocation(id, "u_window_rect");
    window_size_uniform = glGetUniformLocation(id, "u_window_size");
    custom_uniforms = std::make_unique<CustomUniforms>(id);

    // The content's sampler names its planes as the window programs do; point
    // them at the units that the content binds them to.
    glUseProgram(id);
    if (auto const single = glGetUniformLocation(id, "tex"); single >= 0)
        glUniform1i(single, 0);
    for (int i = 0; i < blur_texture_unit; ++i)
    {
        auto const name = "tex[" + std::to_string(i) + "]";
        if (auto const plane = glGetUniformLocation(id, name.c_str()); plane >= 0)
            glUniform1i(plane, i);
    }
    glUniform1i(glGetUniformLocation(id, "blur_tex"), blur_texture_unit);
}

Blur::Blur(std::shared_ptr<SamplerRegistry> sampler_registry) :
    sampler_registry { std::move(sampler_registry) },
    composite_vertex { compile_shader(GL_VERTEX_SHADER, composite_vertex_src) }
{
    GLuint const pass_vertex = compile_shader(GL_VERTEX_SHADER, pass_vertex_src);
    try
    {
        down.link(pass_vertex, compile_shader(GL_FRAGMENT_SHADER, std::string(pass_fragment_header) + down_fragment_body));
        up.link(pass_vertex, compile_shader(GL_FRAGMENT_SHADER, std::string(pass_fragment_header) + up_fragment_body));
        // The program that every other falls back to must exist from the start.
        if (!composite_for(nullptr, std::nullopt))
            throw std::runtime_error("Unable to build the blur composite program");
    }
    catch (...)
    {
        glDeleteShader(pass_vertex);
        glDeleteShader(composite_vertex);
        throw;
    }
    glDeleteShader(pass_vertex);
}

Blur::~Blur()
{
    for (auto& level : levels)
        level.destroy();
    glDeleteProgram(down.id);
    glDeleteProgram(up.id);
    for (auto const& variant : composite_variants)
    {
        if (variant.program)
            glDeleteProgram(variant.program->id);
    }
    glDeleteShader(composite_vertex);
    if (geometry_composite_vertex)
        glDeleteShader(geometry_composite_vertex);
}

Blur::CompositeProgram const* Blur::composite_for(
    Program const* content_program,
    std::optional<uint8_t> geometry_shader_id)
{
    // A content program built without a sampler of its own cannot be read.
    if (content_program && content_program->sample_fragment.empty())
        content_program = nullptr;

    GLuint const content_id = content_program ? content_program->data.id : 0;
    for (auto const& variant : composite_variants)
    {
        if (variant.content_program == content_id && variant.geometry_shader_id == geometry_shader_id)
            return variant.program.get();
    }

    std::optional<std::string> geometry_src;
    if (geometry_shader_id)
    {
        // Not cached when missing: the shader may yet be registered under this id.
        geometry_src = sampler_registry->geometry_shader_source(*geometry_shader_id);
        if (!geometry_src)
            return nullptr;
    }

    std::unique_ptr<CompositeProgram> program;
    try
    {
        auto const fragment_src = build_composite_fragment_src(
            content_program ? content_program->extension_fragment : std::string {},
            content_program ? content_program->sample_fragment : std::string { opaque_sample_fragment },
            geometry_src.has_value());

        GLuint id = 0;
        if (geometry_src)
        {
            if (!geometry_composite_vertex)
                geometry_composite_vertex = compile_shader(GL_VERTEX_SHADER, geometry_composite_vertex_src);
            GLuint const geometry = compile_shader(GL_GEOMETRY_SHADER, *geometry_src);
            GLuint fragment = 0;
            try
            {
                fragment = compile_shader(GL_FRAGMENT_SHADER, fragment_src);
            }
            catch (...)
            {
                glDeleteShader(geometry);
                throw;
            }
            id = link_program({ geometry_composite_vertex, geometry, fragment }, { geometry, fragment });
        }
        else
            id = link_program(composite_vertex, compile_shader(GL_FRAGMENT_SHADER, fragment_src));

        program = std::make_unique<CompositeProgram>();
        program->adopt(id, content_program != nullptr);
    }
    catch (std::exception const& e)
    {
        if (geometry_shader_id)
            mir::log_warning("Unable to blur behind windows deformed by geometry shader %d: %s",
                static_cast<int>(*geometry_shader_id), e.what());
        else
            mir::log_warning("Unable to read the content of windows when blurring behind them: %s", e.what());
    }

    composite_variants.push_back({ content_id, geometry_shader_id, std::move(program) });
    return composite_variants.back().program.get();
}

void Blur::run_pass(
    PassProgram const& program,
    Target const& src,
    glm::ivec2 src_size,
    Target const& dst,
    glm::ivec2 dst_size,
    float offset) const
{
    // The triangle covers the target's valid region, and its texture coordinates
    // span the source's valid region, so neither sees the rest of its allocation.
    glm::vec2 const uv_extent = glm::vec2 { src_size } / glm::vec2 { src.allocated };
    GLfloat const positions[] = { -1.f, -1.f, 3.f, -1.f, -1.f, 3.f };
    GLfloat const texcoords[] = { 0.f, 0.f, 2.f * uv_extent.x, 0.f, 0.f, 2.f * uv_extent.y };

    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, dst.framebuffer);
    glViewport(0, 0, dst_size.x, dst_size.y);
    glUseProgram(program.id);

    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, src.texture);
    glUniform1i(program.tex_uniform, 0);
    glm::vec2 const halfpixel = 0.5f / glm::vec2 { src.allocated };
    glUniform2f(program.halfpixel_uniform, halfpixel.x, halfpixel.y);
    glUniform1f(program.offset_uniform, offset);
    auto const uv_max = uv_max_of(src_size, src.allocated);
    glUniform2f(program.uv_max_uniform, uv_max.x, uv_max.y);

    glEnableVertexAttribArray(static_cast<GLuint>(program.position_attr));
    glEnableVertexAttribArray(static_cast<GLuint>(program.texcoord_attr));
    glVertexAttribPointer(static_cast<GLuint>(program.position_attr), 2, GL_FLOAT, GL_FALSE, 0, positions);
    glVertexAttribPointer(static_cast<GLuint>(program.texcoord_attr), 2, GL_FLOAT, GL_FALSE, 0, texcoords);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    glDisableVertexAttribArray(static_cast<GLuint>(program.texcoord_attr));
    glDisableVertexAttribArray(static_cast<GLuint>(program.position_attr));
}

glm::ivec2 Blur::blur_region(blur::PixelRect const& region, GLuint source_framebuffer, int passes, float offset)
{
    glm::ivec2 const base { region.width, region.height };
    if (levels.size() < static_cast<size_t>(passes + 1))
        levels.resize(static_cast<size_t>(passes + 1));
    for (int i = 0; i <= passes; ++i)
        levels[static_cast<size_t>(i)].ensure(blur::level_size(base, i));

    // The backdrop cannot be sampled from the framebuffer that is being drawn
    // into, so it is copied out first.
    glBindFramebuffer(GL_READ_FRAMEBUFFER, source_framebuffer);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, levels[0].framebuffer);
    glBlitFramebuffer(
        region.x, region.y, region.x + region.width, region.y + region.height,
        0, 0, region.width, region.height,
        GL_COLOR_BUFFER_BIT, GL_NEAREST);

    for (int i = 0; i < passes; ++i)
    {
        auto const from = static_cast<size_t>(i);
        run_pass(down, levels[from], blur::level_size(base, i), levels[from + 1], blur::level_size(base, i + 1), offset);
    }
    for (int i = passes - 1; i >= 0; --i)
    {
        auto const to = static_cast<size_t>(i);
        run_pass(up, levels[to + 1], blur::level_size(base, i + 1), levels[to], blur::level_size(base, i), offset);
    }

    return base;
}

void Blur::composite(
    CompositeProgram const& program,
    Window const& window,
    Content const& content,
    std::vector<Area> const& areas,
    std::optional<Geometry> const& geometry,
    blur::PixelRect const& region,
    glm::ivec2 base,
    BlurConfiguration const& config,
    glm::mat4 const& display_transform,
    glm::mat4 const& screen_to_gl_coords)
{
    glEnable(GL_BLEND);
    glBlendFuncSeparate(GL_ONE, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    glUseProgram(program.id);

    auto const& result = levels[0];
    glActiveTexture(GL_TEXTURE0 + blur_texture_unit);
    glBindTexture(GL_TEXTURE_2D, result.texture);
    glActiveTexture(GL_TEXTURE0);
    if (program.reads_content)
        content.bind();

    // A geometry shader may read the window's own uniforms. They are uploaded
    // first, so that none of them can stand in for the blur's.
    if (geometry && geometry->uniforms)
        program.custom_uniforms->upload(*geometry->uniforms);

    glUniformMatrix4fv(program.screen_to_gl_coords_uniform, 1, GL_FALSE, glm::value_ptr(screen_to_gl_coords));
    glUniformMatrix4fv(program.display_transform_uniform, 1, GL_FALSE, glm::value_ptr(display_transform));
    glUniformMatrix4fv(program.workspace_transform_uniform, 1, GL_FALSE, glm::value_ptr(window.workspace_transform));
    glUniformMatrix4fv(program.transform_uniform, 1, GL_FALSE, glm::value_ptr(window.transform));
    glUniform2f(program.center_uniform, window.center.x, window.center.y);
    glUniform2f(program.surface_size_uniform, window.size.x, window.size.y);
    glUniform1f(program.corner_radius_uniform, window.corner_radius);
    glUniform1f(program.opacity_uniform, window.opacity);
    glUniform2f(program.region_origin_uniform, static_cast<float>(region.x), static_cast<float>(region.y));
    glUniform2f(program.texture_size_uniform, static_cast<float>(result.allocated.x), static_cast<float>(result.allocated.y));
    auto const uv_max = uv_max_of(base, result.allocated);
    glUniform2f(program.uv_max_uniform, uv_max.x, uv_max.y);
    glUniform1f(program.noise_uniform, config.noise);
    glUniform1f(program.brightness_uniform, config.brightness);
    glUniform1f(program.saturation_uniform, config.saturation);

    // The content is drawn by a quad of its own, which need not match the
    // window's; both are linear in screen position, so one maps onto the other.
    auto const content_origin = content.map.texcoord_at(window.top_left);
    auto const content_extent = content.map.texcoord_at(window.top_left + window.size) - content_origin;
    glUniform2f(program.content_origin_uniform, content_origin.x, content_origin.y);
    glUniform2f(program.content_extent_uniform, content_extent.x, content_extent.y);
    auto const lo = content.map.texcoord_lo();
    auto const hi = content.map.texcoord_hi();
    glUniform2f(program.content_lo_uniform, lo.x, lo.y);
    glUniform2f(program.content_hi_uniform, hi.x, hi.y);
    glUniform1f(program.content_has_alpha_uniform, program.reads_content ? 1.f : 0.f);

    if (geometry)
    {
        glm::mat4 const world_to_clip = display_transform * screen_to_gl_coords;
        glUniformMatrix4fv(program.world_to_clip_uniform, 1, GL_FALSE, glm::value_ptr(world_to_clip));
        glm::vec2 const size = glm::max(geometry->window_size, glm::vec2 { 1.f });
        glUniform4f(program.window_rect_uniform, geometry->window_top_left.x, geometry->window_top_left.y, size.x, size.y);
        glUniform2f(program.window_size_uniform, size.x, size.y);
    }

    // Every area is drawn as part of the window, so that the rounded corners are
    // cut from the window's shape and not from the area's.
    positions.clear();
    texcoords.clear();
    for (auto const& area : areas)
    {
        glm::vec2 const corners[] = {
            area.top_left,
            area.top_left + glm::vec2 { area.size.x, 0.f },
            area.top_left + glm::vec2 { 0.f, area.size.y },
            area.top_left + glm::vec2 { 0.f, area.size.y },
            area.top_left + glm::vec2 { area.size.x, 0.f },
            area.top_left + area.size
        };
        for (auto const& corner : corners)
        {
            positions.insert(positions.end(), { corner.x, corner.y, 0.f });
            glm::vec2 const texcoord = (corner - window.top_left) / window.size;
            texcoords.insert(texcoords.end(), { texcoord.x, texcoord.y });
        }
    }

    auto const position_attr = static_cast<GLuint>(program.position_attr);
    auto const texcoord_attr = static_cast<GLuint>(program.texcoord_attr);
    glEnableVertexAttribArray(position_attr);
    glEnableVertexAttribArray(texcoord_attr);
    glVertexAttribPointer(position_attr, 3, GL_FLOAT, GL_FALSE, 0, positions.data());
    glVertexAttribPointer(texcoord_attr, 2, GL_FLOAT, GL_FALSE, 0, texcoords.data());
    glDrawArrays(GL_TRIANGLES, 0, static_cast<GLsizei>(areas.size() * 6));
    glDisableVertexAttribArray(texcoord_attr);
    glDisableVertexAttribArray(position_attr);
}

void Blur::draw(
    Window const& window,
    Content const& content,
    std::vector<Area> const& areas,
    std::optional<Geometry> const& requested_geometry,
    BlurConfiguration const& config,
    glm::mat4 const& display_transform,
    glm::mat4 const& screen_to_gl_coords)
{
    if (window.opacity <= 0.f || window.size.x <= 0.f || window.size.y <= 0.f || areas.empty())
        return;

    // Pick the program first, as whether the window is deformed decides how
    // much of the backdrop is needed. Without its geometry shader the blur is
    // drawn flat, as the window itself is when the shader cannot be built.
    bool const read_content = content.has_alpha && content.program && content.bind;
    Program const* const content_program = read_content ? content.program : nullptr;
    auto geometry = requested_geometry;
    CompositeProgram const* program = nullptr;
    if (geometry)
    {
        program = composite_for(content_program, geometry->id);
        if (!program && content_program)
            program = composite_for(nullptr, geometry->id);
        if (!program)
            geometry.reset();
    }
    if (!program)
        program = composite_for(content_program, std::nullopt);
    if (!program)
        program = composite_for(nullptr, std::nullopt);
    if (!program)
        return;

    GLint saved_draw_fb = 0, saved_read_fb = 0, saved_array_buffer = 0;
    GLint saved_viewport[4];
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &saved_draw_fb);
    glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &saved_read_fb);
    glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &saved_array_buffer);
    glGetIntegerv(GL_VIEWPORT, saved_viewport);
    GLboolean const blend_was_enabled = glIsEnabled(GL_BLEND);

    blur::PixelRect const viewport { saved_viewport[0], saved_viewport[1], saved_viewport[2], saved_viewport[3] };
    int const passes = std::clamp(config.passes, BlurConfiguration::min_passes, BlurConfiguration::max_passes);
    float const offset = std::max(config.offset, 0.f);
    int const padding = blur::reach(passes, offset);

    std::vector<Area> visible;
    std::vector<blur::PixelRect> regions;
    if (geometry)
    {
        // A geometry shader may move the window anywhere, past any bounds that
        // could be worked out here, so the whole output's backdrop is blurred.
        // It is only attached while the window is animating.
        visible = areas;
        regions = { viewport };
    }
    else
    {
        // Where each area lands in the framebuffer, grown by a margin for the
        // samples near its edge to land in. Areas that are off-screen are dropped.
        for (auto const& area : areas)
        {
            auto const bounds = blur::framebuffer_bounds(
                area.top_left,
                area.size,
                window.center,
                window.transform,
                window.workspace_transform,
                display_transform * screen_to_gl_coords,
                viewport);
            if (blur::pad_and_clamp(bounds, 0, viewport).empty())
                continue;
            visible.push_back(area);
            regions.push_back(blur::pad_and_clamp(bounds, padding, viewport));
        }

        // Areas whose margins meet are blurred together, see [blur::must_merge].
        if (regions.size() > 1 && blur::must_merge(regions))
            regions = { blur::bounding_box(regions) };
    }
    if (visible.empty() || regions.front().empty())
        return;

    glBindBuffer(GL_ARRAY_BUFFER, 0);
    for (size_t i = 0; i < regions.size(); ++i)
    {
        glDisable(GL_BLEND);
        auto const base = blur_region(regions[i], static_cast<GLuint>(saved_draw_fb), passes, offset);

        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, static_cast<GLuint>(saved_draw_fb));
        glViewport(saved_viewport[0], saved_viewport[1], saved_viewport[2], saved_viewport[3]);

        auto const& drawn = regions.size() == 1 ? visible : std::vector<Area> { visible[i] };
        composite(*program, window, content, drawn, geometry, regions[i], base, config, display_transform, screen_to_gl_coords);
    }

    glBindFramebuffer(GL_READ_FRAMEBUFFER, static_cast<GLuint>(saved_read_fb));
    glBindBuffer(GL_ARRAY_BUFFER, static_cast<GLuint>(saved_array_buffer));
    if (!blend_was_enabled)
        glDisable(GL_BLEND);
}
