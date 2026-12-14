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

#include "blur_pass.h"
#include "pass_chain.h"
#include "program_cache.h"
#include "shader_modules.h"
#include "tessellation_helpers.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <exception>
#include <mir/graphics/buffer.h>
#include <mir/graphics/platform.h>
#include <mir/graphics/renderable.h>
#if __has_include(<mir/graphics/rendering_providers.h>)
#include <mir/graphics/rendering_providers.h>
#endif
#include <mir/graphics/texture.h>
#include <mir/log.h>

namespace mg = mir::graphics;
namespace mgl = mir::gl;
namespace geom = mir::geometry;
namespace modules = miracle::shader_modules;
using namespace miracle;

namespace
{
/// The texture unit that the blurred backdrop is bound to: clear of the units
/// that a client buffer binds its planes to, and of `u_src` and `u_original`.
constexpr int backdrop_texture_unit = 10;
static_assert(backdrop_texture_unit > modules::src_texture_unit);
static_assert(backdrop_texture_unit > modules::original_texture_unit);

// NOTE: The effects below fill the effect slot of [shader_modules], so they
// read their input through `src(uv)` and never see a sampler of the input.

/// The uniforms shared by both kawase effects, which read the previous level
/// through `src`. Samples are kept off the edge of the level's valid region,
/// which is all that `src` can see.
constexpr std::string_view kawase_common = R"(
// How far apart the samples are taken, in texels of the level that is read.
uniform float u_blur_offset;
// Half of one texel of the level that is read, in its [0, 1] coordinates.
uniform vec2 u_blur_halfpixel;

vec4 tap(vec2 uv)
{
    return src(clamp(uv, u_blur_halfpixel, vec2(1.0) - u_blur_halfpixel));
}
)";

/// The dual-kawase downsample: the center and the four diagonal neighbours.
constexpr std::string_view kawase_down_body = R"(
vec4 effect(vec2 uv)
{
    vec2 o = u_blur_halfpixel * u_blur_offset;
    vec4 sum = tap(uv) * 4.0;
    sum += tap(uv - o);
    sum += tap(uv + o);
    sum += tap(uv + vec2(o.x, -o.y));
    sum += tap(uv - vec2(o.x, -o.y));
    return sum / 8.0;
}
)";

/// The dual-kawase upsample: a ring of eight samples, the diagonals weighted double.
constexpr std::string_view kawase_up_body = R"(
vec4 effect(vec2 uv)
{
    vec2 o = u_blur_halfpixel * u_blur_offset;
    vec4 sum = tap(uv + vec2(-o.x * 2.0, 0.0));
    sum += tap(uv + vec2(-o.x, o.y)) * 2.0;
    sum += tap(uv + vec2(0.0, o.y * 2.0));
    sum += tap(uv + vec2(o.x, o.y)) * 2.0;
    sum += tap(uv + vec2(o.x * 2.0, 0.0));
    sum += tap(uv + vec2(o.x, -o.y)) * 2.0;
    sum += tap(uv + vec2(0.0, -o.y * 2.0));
    sum += tap(uv + vec2(-o.x, -o.y)) * 2.0;
    return sum / 12.0;
}
)";

/// Draws the blurred backdrop beneath a window's content. It is drawn by a
/// program that places, deforms and shapes it exactly as the content is, and
/// `src` reads the content itself.
constexpr std::string_view backdrop_effect = R"(
uniform sampler2D u_backdrop;
// xy: where the blurred region starts, in framebuffer pixels.
// zw: the allocated size of u_backdrop, in pixels.
uniform vec4 u_backdrop_rect;
// The texture coordinate of the center of the last texel of u_backdrop that
// holds this region; the texture may be larger than the region.
uniform vec2 u_backdrop_uv_max;
uniform float u_blur_noise;
uniform float u_blur_brightness;
uniform float u_blur_saturation;
// The content alpha up to which the blur fades in; 0 for none.
uniform float u_blur_ignore_alpha;

float blur_hash(vec2 p)
{
    return fract(sin(dot(p, vec2(12.9898, 78.233))) * 43758.5453);
}

vec4 effect(vec2 uv)
{
    // Nothing of the window is drawn where its content is entirely
    // transparent, so there is nothing to blur behind there either.
    float content_alpha = src(uv).a;
    if (content_alpha <= 0.0)
        return vec4(0.0);

    // Barely visible content, like the faint tail of a client-side shadow,
    // is only blurred behind in proportion, so that the blur does not reach
    // out past what can be seen of the window.
    float strength = u_blur_ignore_alpha > 0.0
        ? smoothstep(0.0, u_blur_ignore_alpha, content_alpha)
        : 1.0;

    // The backdrop holds the framebuffer region 1:1, so the fragment's own
    // position finds it however the output is rotated and the window deformed.
    vec2 halfpixel = vec2(0.5) / u_backdrop_rect.zw;
    vec2 backdrop_uv = clamp((gl_FragCoord.xy - u_backdrop_rect.xy) / u_backdrop_rect.zw, halfpixel, u_backdrop_uv_max);
    vec3 color = texture(u_backdrop, backdrop_uv).rgb;

    float luma = dot(color, vec3(0.2126, 0.7152, 0.0722));
    color = mix(vec3(luma), color, u_blur_saturation) * u_blur_brightness;
    color += (blur_hash(gl_FragCoord.xy) - 0.5) * u_blur_noise;

    return vec4(clamp(color, 0.0, 1.0), 1.0) * strength;
}
)";

std::unique_ptr<Program> build_kawase(std::string_view body)
{
    std::string effect { kawase_common };
    effect += body;
    return std::make_unique<Program>(
        modules::vertex_source(modules::Place::fullscreen),
        modules::fragment_source({
            .sampling = modules::Sampling::textures,
            .effect = effect,
            .shape = modules::Shape::none,
            .output = modules::Output::raw,
        }));
}

/// The area that a window is drawn in, the way the place slot wants it. The
/// same as the [ContentPass] hands it over, so that a geometry shader deforms
/// the backdrop just as it deforms the content.
glm::vec4 window_rect_of(WindowParams const& window)
{
    auto const& rect = window.window_rect;
    return {
        static_cast<float>(rect.top_left.x.as_int()),
        static_cast<float>(rect.top_left.y.as_int()),
        std::max(static_cast<float>(rect.size.width.as_int()), 1.f),
        std::max(static_cast<float>(rect.size.height.as_int()), 1.f)
    };
}

glm::vec2 top_left_of(geom::Rectangle const& rect)
{
    return { static_cast<float>(rect.left().as_int()), static_cast<float>(rect.top().as_int()) };
}

glm::vec2 bottom_right_of(geom::Rectangle const& rect)
{
    return { static_cast<float>(rect.right().as_int()), static_cast<float>(rect.bottom().as_int()) };
}

glm::vec2 uv_max_of(glm::ivec2 valid, glm::ivec2 allocated)
{
    return (glm::vec2 { valid } - 0.5f) / glm::vec2 { allocated };
}

/// Saves the read framebuffer and restores it when it goes out of scope.
class ScopedReadFramebuffer
{
public:
    ScopedReadFramebuffer()
    {
        glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &framebuffer);
    }

    ~ScopedReadFramebuffer()
    {
        glBindFramebuffer(GL_READ_FRAMEBUFFER, static_cast<GLuint>(framebuffer));
    }

    ScopedReadFramebuffer(ScopedReadFramebuffer const&) = delete;
    ScopedReadFramebuffer& operator=(ScopedReadFramebuffer const&) = delete;

private:
    GLint framebuffer = 0;
};
}

void BlurPass::Level::ensure(glm::ivec2 size)
{
    if (texture && size.x <= allocated.x && size.y <= allocated.y)
        return;

    allocated = glm::max(size, allocated);
    texture = make_gl_texture(geom::Size { allocated.x, allocated.y });

    // Linear filtering is what lets every kawase sample average four texels.
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

    framebuffer = make_gl_framebuffer(texture);
}

BlurPass::BlurPass(
    std::shared_ptr<mg::GLRenderingProvider> gl_interface,
    ProgramCache& programs) :
    gl_interface { std::move(gl_interface) },
    programs { programs }
{
}

BlurPass::~BlurPass() = default;

void BlurPass::begin_frame(BlurConfiguration const& frame_config, glm::mat4 const& frame_world_to_clip)
{
    config = frame_config;
    world_to_clip = frame_world_to_clip;
    passes = std::clamp(config.passes, BlurConfiguration::min_passes, BlurConfiguration::max_passes);
    offset = std::max(config.offset, 0.f);
}

bool BlurPass::ensure_kawase()
{
    if (kawase_failed)
        return false;
    if (down && up)
        return true;

    try
    {
        down = build_kawase(kawase_down_body);
        up = build_kawase(kawase_up_body);
        return true;
    }
    catch (std::exception const& e)
    {
        mir::log_error("Unable to build the blur programs, nothing will be blurred: %s", e.what());
        down.reset();
        up.reset();
        kawase_failed = true;
        return false;
    }
}

Program const* BlurPass::select(ProgramKey key)
{
    if (auto const* const program = programs.get(key))
        return program;

    // Better a backdrop that does not follow its window than none at all.
    if (!key.deform)
        return nullptr;

    key.deform.reset();
    return programs.get(key);
}

BlurPass::EffectLocations const& BlurPass::locations_of(Program const& program)
{
    for (auto const& [known, locations] : effect_locations)
    {
        if (known == &program)
            return locations;
    }

    EffectLocations const locations {
        .offset = program.uniform_location("u_blur_offset"),
        .halfpixel = program.uniform_location("u_blur_halfpixel"),
        .backdrop_rect = program.uniform_location("u_backdrop_rect"),
        .backdrop_uv_max = program.uniform_location("u_backdrop_uv_max"),
        .noise = program.uniform_location("u_blur_noise"),
        .brightness = program.uniform_location("u_blur_brightness"),
        .saturation = program.uniform_location("u_blur_saturation"),
        .ignore_alpha = program.uniform_location("u_blur_ignore_alpha"),
    };

    // Which texture unit a sampler reads never changes, so it is set for good.
    program.use();
    if (auto const backdrop = program.uniform_location("u_backdrop"); backdrop >= 0)
        glUniform1i(backdrop, backdrop_texture_unit);

    effect_locations.emplace_back(&program, locations);
    return effect_locations.back().second;
}

void BlurPass::run_kawase(Program const& program, Level const& src, glm::ivec2 src_size, Level const& dst, glm::ivec2 dst_size)
{
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, dst.framebuffer);
    glViewport(0, 0, dst_size.x, dst_size.y);

    // `src` reads only the part of the level that holds this region.
    program.use();
    program.set(PassChain::bind_inputs(
        PassSource { .texture_id = src.texture },
        PassResult {
            .texture_id = src.texture,
            .u_max = static_cast<float>(src_size.x) / static_cast<float>(src.allocated.x),
            .v_max = static_cast<float>(src_size.y) / static_cast<float>(src.allocated.y),
        }));

    auto const& locations = locations_of(program);
    glUniform1f(locations.offset, offset);
    glUniform2f(locations.halfpixel, 0.5f / static_cast<float>(src_size.x), 0.5f / static_cast<float>(src_size.y));

    // The full-screen triangle is worked out from gl_VertexID alone.
    glDrawArrays(GL_TRIANGLES, 0, 3);
}

glm::ivec2 BlurPass::blur_region(geom::Rectangle const& region, GLuint source_framebuffer)
{
    glm::ivec2 const base { region.size.width.as_int(), region.size.height.as_int() };
    if (levels.size() < static_cast<size_t>(passes + 1))
        levels.resize(static_cast<size_t>(passes + 1));
    for (int i = 0; i <= passes; ++i)
        levels[static_cast<size_t>(i)].ensure(blur::level_size(base, i));

    // The backdrop cannot be sampled from the framebuffer that is being drawn
    // into, so it is copied out first.
    glBindFramebuffer(GL_READ_FRAMEBUFFER, source_framebuffer);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, levels[0].framebuffer);
    glBlitFramebuffer(
        region.left().as_int(), region.top().as_int(), region.right().as_int(), region.bottom().as_int(),
        0, 0, base.x, base.y,
        GL_COLOR_BUFFER_BIT, GL_NEAREST);

    // A pass must overwrite its target, not blend into it.
    ScopedBlendDisable const no_blend;
    for (int i = 0; i < passes; ++i)
    {
        auto const from = static_cast<size_t>(i);
        run_kawase(*down, levels[from], blur::level_size(base, i), levels[from + 1], blur::level_size(base, i + 1));
    }
    for (int i = passes - 1; i >= 0; --i)
    {
        auto const to = static_cast<size_t>(i);
        run_kawase(*up, levels[to + 1], blur::level_size(base, i + 1), levels[to], blur::level_size(base, i));
    }

    return base;
}

void BlurPass::draw(DrawItem const& item)
{
    if (!item.blur || !config.enabled)
        return;

    float const opacity = blur::opacity(item.window.alpha);
    if (!blur::is_visible(opacity) || !ensure_kawase())
        return;

    auto const& renderable = *item.renderable;
    auto const texture = gl_interface->as_texture(renderable.buffer());
    bool const top_row_first = texture->layout() == mg::gl::Texture::Layout::TopRowFirst;
    auto const& client = dynamic_cast<ClientSampler const&>(texture->shader(programs));

    // Step 1: Pick the program. It is the one that draws the content, but with
    // the backdrop as its effect, so that the backdrop lands exactly beneath
    // the content however it is transformed, deformed or rounded.
    auto const* const program = select(ProgramKey {
        .place = modules::Place::window,
        .deform = item.window.geometry_shader_id,
        .sampling = modules::Sampling::client,
        .client = &client,
        .effect = { .kind = EffectRef::Kind::builtin, .source = backdrop_effect },
        .shape = modules::Shape::rounded_rect,
        .output = modules::Output::premultiplied,
    });
    if (!program)
        return;

    // Step 2: Find where the content is drawn, from the same quad that the
    // [ContentPass] draws it with.
    auto const quad = item.dest
        ? mgl::tessellate_texture_into_rectangle(
              *item.dest, renderable.buffer()->size(), renderable.src_bounds(), top_row_first, item.clip)
        : mgl::tessellate_renderable_into_rectangle(
              renderable, geom::Displacement { 0, 0 }, top_row_first, item.clip);
    std::array<glm::vec2, 4> quad_positions, quad_texcoords;
    int const quad_vertices = std::min(quad.nvertices, static_cast<int>(quad_positions.size()));
    if (quad_vertices <= 0)
        return;
    glm::vec2 content_min { quad.vertices[0].position[0], quad.vertices[0].position[1] };
    glm::vec2 content_max = content_min;
    for (int i = 0; i < quad_vertices; ++i)
    {
        auto const index = static_cast<size_t>(i);
        quad_positions[index] = { quad.vertices[i].position[0], quad.vertices[i].position[1] };
        quad_texcoords[index] = { quad.vertices[i].texcoord[0], quad.vertices[i].texcoord[1] };
        content_min = glm::min(content_min, quad_positions[index]);
        content_max = glm::max(content_max, quad_positions[index]);
    }
    auto const content_map = blur::content_map(quad_positions.data(), quad_texcoords.data(), quad_vertices);

    // Step 3: Only the parts that the client has not declared opaque can be
    // seen through, and only those are blurred behind.
    opaque.clear();
    if (item.blur->opaque_region)
        opaque.assign(item.blur->opaque_region->begin(), item.blur->opaque_region->end());
    glm::ivec2 const content_lo { glm::floor(content_min) };
    glm::ivec2 const content_hi { glm::ceil(content_max) };
    auto const pieces = blur::subtract(
        geom::Rectangle {
            { content_lo.x,                content_lo.y                },
            { content_hi.x - content_lo.x, content_hi.y - content_lo.y }
    },
        opaque);
    if (pieces.empty())
        return;

    // Step 4: Work out which parts of the framebuffer have to be blurred.
    GLint draw_framebuffer = 0;
    GLint gl_viewport[4];
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &draw_framebuffer);
    glGetIntegerv(GL_VIEWPORT, gl_viewport);
    geom::Rectangle const viewport {
        { gl_viewport[0], gl_viewport[1] },
        { gl_viewport[2], gl_viewport[3] }
    };
    int const padding = blur::reach(passes, offset);

    // Pieces are clipped to the content, as the whole pixels of the
    // subtraction may poke out of a quad on fractional coordinates.
    struct Piece
    {
        glm::vec2 min;
        glm::vec2 max;
    };
    std::vector<Piece> visible;
    regions.clear();
    if (item.window.geometry_shader_id)
    {
        // A geometry shader may move the window anywhere, past any bounds that
        // could be worked out here, so the whole of the output's backdrop is
        // blurred. Shaders are only attached while a window is animating.
        for (auto const& piece : pieces)
            visible.push_back({ glm::max(top_left_of(piece), content_min),
                glm::min(bottom_right_of(piece), content_max) });
        regions.push_back(viewport);
    }
    else
    {
        // Where each piece lands in the framebuffer, grown by a margin for the
        // samples near its edge to land in. Pieces that are off-screen are dropped.
        for (auto const& piece : pieces)
        {
            Piece const clipped {
                glm::max(top_left_of(piece), content_min),
                glm::min(bottom_right_of(piece), content_max)
            };
            auto const bounds = blur::framebuffer_bounds(
                clipped.min,
                clipped.max - clipped.min,
                item.pivot,
                item.transform,
                item.window.workspace_transform,
                world_to_clip,
                viewport);
            if (blur::is_empty(blur::pad_and_clamp(bounds, 0, viewport)))
                continue;
            visible.push_back(clipped);
            regions.push_back(blur::pad_and_clamp(bounds, padding, viewport));
        }

        // Pieces whose margins meet are blurred together, see [blur::must_merge].
        if (regions.size() > 1 && blur::must_merge(regions))
            regions = { blur::bounding_box(regions) };
    }
    if (visible.empty() || blur::is_empty(regions.front()))
        return;

    ScopedRenderTarget const restore_target;
    ScopedReadFramebuffer const restore_read;

    for (size_t r = 0; r < regions.size(); ++r)
    {
        auto const& region = regions[r];
        auto const base = blur_region(region, static_cast<GLuint>(draw_framebuffer));

        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, static_cast<GLuint>(draw_framebuffer));
        glViewport(gl_viewport[0], gl_viewport[1], gl_viewport[2], gl_viewport[3]);

        // Step 5: Draw the blurred backdrop back, in the shape of the content.
        // A single region holds every piece; otherwise each has its own.
        vertices.clear();
        auto const add_piece = [&](Piece const& piece)
        {
            glm::vec2 const corners[] = {
                piece.min,
                { piece.max.x, piece.min.y },
                { piece.min.x, piece.max.y },
                { piece.min.x, piece.max.y },
                { piece.max.x, piece.min.y },
                piece.max
            };
            for (auto const& corner : corners)
                vertices.push_back({
                    glm::vec3 { corner, 0.f },
                    content_map.texcoord_at(corner)
                });
        };
        if (regions.size() == 1)
        {
            for (auto const& piece : visible)
                add_piece(piece);
        }
        else
            add_piece(visible[r]);

        program->use();
        program->set(PlaceUniforms {
            .transform = item.transform,
            .workspace_transform = item.window.workspace_transform,
            .center = item.pivot,
            .window_rect = window_rect_of(item.window),
        });
        program->set(ShapeUniforms {
            .size = item.shape_size,
            .alpha = opacity,
            .corner_radius = item.corner_radius,
        });
        // A geometry shader may read the window's own uniforms. They are set
        // first, so that none of them can stand in for the blur's.
        program->set(*item.window.uniforms);

        auto const& locations = locations_of(*program);
        auto const& result = levels[0];
        glUniform4f(locations.backdrop_rect,
            static_cast<float>(region.left().as_int()), static_cast<float>(region.top().as_int()),
            static_cast<float>(result.allocated.x), static_cast<float>(result.allocated.y));
        auto const uv_max = uv_max_of(base, result.allocated);
        glUniform2f(locations.backdrop_uv_max, uv_max.x, uv_max.y);
        glUniform1f(locations.noise, config.noise);
        glUniform1f(locations.brightness, config.brightness);
        glUniform1f(locations.saturation, config.saturation);
        glUniform1f(locations.ignore_alpha, std::clamp(config.ignore_alpha, 0.f, 1.f));

        glEnable(GL_BLEND);
        glBlendFuncSeparate(GL_ONE, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);

        // The quads live in client memory, which only the default vertex array can draw from.
        glBindVertexArray(0);
        glBindBuffer(GL_ARRAY_BUFFER, 0);
        glEnableVertexAttribArray(modules::position_location);
        glEnableVertexAttribArray(modules::uv_location);
        glVertexAttribPointer(modules::position_location, 3, GL_FLOAT, GL_FALSE,
            sizeof(Vertex), reinterpret_cast<char const*>(vertices.data()) + offsetof(Vertex, position));
        glVertexAttribPointer(modules::uv_location, 2, GL_FLOAT, GL_FALSE,
            sizeof(Vertex), reinterpret_cast<char const*>(vertices.data()) + offsetof(Vertex, uv));

        // if we fail to load the texture, we need to carry on (part of lp:1629275)
        try
        {
            program->set(PassChain::bind_inputs(PassSource { .client = texture.get() }, std::nullopt));
            glActiveTexture(GL_TEXTURE0 + backdrop_texture_unit);
            glBindTexture(GL_TEXTURE_2D, result.texture);
            glActiveTexture(GL_TEXTURE0);

            glDrawArrays(GL_TRIANGLES, 0, static_cast<GLsizei>(vertices.size()));
            texture->add_syncpoint();
        }
        catch (std::exception const&)
        {
        }

        glDisableVertexAttribArray(modules::uv_location);
        glDisableVertexAttribArray(modules::position_location);
    }
}
