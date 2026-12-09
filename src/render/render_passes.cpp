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

#define GLM_FORCE_RADIANS

#include "render_passes.h"
#include "pass_chain.h"
#include "program_cache.h"
#include "tessellation_helpers.h"

#include <algorithm>
#include <cstddef>
#include <exception>
#include <glm/gtc/matrix_transform.hpp>
#include <iterator>
#include <mir/graphics/buffer.h>
#include <mir/graphics/platform.h>
#include <mir/graphics/renderable.h>
#if __has_include(<mir/graphics/rendering_providers.h>)
#include <mir/graphics/rendering_providers.h>
#endif
#include <mir/graphics/texture.h>

namespace mg = mir::graphics;
namespace mgl = mir::gl;
namespace geom = mir::geometry;
namespace modules = miracle::shader_modules;
using namespace miracle;

namespace
{
struct BorderVertex
{
    glm::vec3 position;
    glm::vec2 uv;
};

BorderVertex const border_vertices[] = {
    { { -0.5f, -0.5f, 0.f }, { 0.f, 0.f } },
    { { 0.5f, -0.5f, 0.f },  { 1.f, 0.f } },
    { { 0.5f, 0.5f, 0.f },   { 1.f, 1.f } },
    { { -0.5f, 0.5f, 0.f },  { 0.f, 1.f } },
};

GLuint const border_indices[] = {
    0, 1, 2,
    2, 3, 0
};

/// The area that a window is drawn in, the way the place slot wants it.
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

void set_blend(BlendMode mode, float alpha)
{
    switch (mode)
    {
    case BlendMode::opaque:
        glDisable(GL_BLEND);
        break;
    case BlendMode::premultiplied:
        glEnable(GL_BLEND);
        glBlendFuncSeparate(GL_ONE, GL_ONE_MINUS_SRC_ALPHA,
            GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
        break;
    case BlendMode::constant_alpha:
        // The texture alpha channel is possibly uninitialized so we must be
        // careful and avoid using SRC_ALPHA (LP: #1423462).
        glEnable(GL_BLEND);
        glBlendColor(0.0f, 0.0f, 0.0f, alpha);
        glBlendFuncSeparate(GL_ONE, GL_ONE_MINUS_CONSTANT_ALPHA,
            GL_ZERO, GL_ONE);
        break;
    }
}

VertexArrayHandle make_border_vertex_array(GLuint vertices, GLuint indices)
{
    GLuint id = 0;
    glGenVertexArrays(1, &id);
    VertexArrayHandle vertex_array { id };

    glBindVertexArray(vertex_array);
    glBindBuffer(GL_ARRAY_BUFFER, vertices);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, indices);
    glEnableVertexAttribArray(modules::position_location);
    glEnableVertexAttribArray(modules::uv_location);
    glVertexAttribPointer(modules::position_location, 3, GL_FLOAT, GL_FALSE,
        sizeof(BorderVertex), reinterpret_cast<void*>(offsetof(BorderVertex, position)));
    glVertexAttribPointer(modules::uv_location, 2, GL_FLOAT, GL_FALSE,
        sizeof(BorderVertex), reinterpret_cast<void*>(offsetof(BorderVertex, uv)));

    // The vertex array remembers the element buffer, so it must be let go of first.
    glBindVertexArray(0);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
    return vertex_array;
}
}

ContentPass::ContentPass(
    std::shared_ptr<mg::GLRenderingProvider> gl_interface,
    ProgramCache& programs) :
    gl_interface { std::move(gl_interface) },
    programs { programs },
    effects { std::make_unique<PassChain>() }
{
}

ContentPass::~ContentPass() = default;

Program const* ContentPass::select(ProgramKey key) const
{
    if (auto const* const program = programs.get(key))
        return program;

    if (!key.deform)
        return nullptr;

    key.deform.reset();
    return programs.get(key);
}

void ContentPass::draw(DrawItem const& item)
{
    auto const& renderable = *item.renderable;
    auto const texture = gl_interface->as_texture(renderable.buffer());
    bool const top_row_first = texture->layout() == mg::gl::Texture::Layout::TopRowFirst;
    auto const buffer_size = renderable.buffer()->size();

    // Every program that draws this buffer has the buffer's sampler in its
    // sample slot. Asking the texture for its "shader" is how Mir hands it over.
    auto const& client = dynamic_cast<ClientSampler const&>(texture->shader(programs));

    // What every program that draws this content has in common.
    ProgramKey const base {
        .place = modules::Place::window,
        .deform = item.window.geometry_shader_id,
        .sampling = modules::Sampling::client,
        .client = &client,
        .shape = modules::Shape::rounded_rect,
        .output = modules::Output::premultiplied,
    };

    // Step 1: Resolve the custom shader, if any. Every pass of it but the
    // last is run off-screen, and the last draws the content into the frame.
    // A shader that has gone missing (its plugin was unloaded, say) or that
    // does not compile leaves the content to be drawn as normal.
    Program const* program = nullptr;
    std::optional<PassResult> chained;
    size_t const pass_count = item.shader_id ? programs.effect_pass_count(*item.shader_id) : 0;
    if (pass_count > 0)
    {
        effect_passes.clear();
        for (size_t i = 0; i + 1 < pass_count; ++i)
        {
            auto const* const pass = programs.get(ProgramKey {
                .place = modules::Place::fullscreen,
                .sampling = i == 0 ? modules::Sampling::client : modules::Sampling::chained_client,
                .client = &client,
                .effect = { EffectRef::Kind::custom, *item.shader_id, static_cast<uint8_t>(i) },
            });
            if (!pass)
                break;
            effect_passes.push_back(pass);
        }

        if (effect_passes.size() + 1 == pass_count)
        {
            auto key = base;
            key.effect = { EffectRef::Kind::custom, *item.shader_id, static_cast<uint8_t>(pass_count - 1) };
            if (!effect_passes.empty())
                key.sampling = modules::Sampling::chained_client;
            program = select(key);
        }

        if (program)
        {
            chained = effects->run_offscreen(
                PassSource { .client = texture.get(), .top_row_first = top_row_first },
                effect_passes,
                buffer_size,
                *item.window.uniforms);
        }
    }

    // Step 2: Without a custom shader, the content is drawn as it is.
    if (!program)
        program = select(base);
    if (!program)
        return;

    // Step 3: Build the quad. The clip is handled here: the quad is cut down
    // and the range of the texture that is read is narrowed to match.
    //
    // The texture coordinates account for a client buffer whose first row is
    // its top row. When there are off-screen passes, they do not have to: the
    // passes produce a texture in GL convention, and the buffer itself is then
    // flipped where it is read instead.
    bool const is_flipped = chained ? false : top_row_first;
    primitives.resize(1);
    primitives[0] = item.dest
        ? mgl::tessellate_texture_into_rectangle(
              *item.dest, buffer_size, renderable.src_bounds(), is_flipped, item.clip)
        : mgl::tessellate_renderable_into_rectangle(
              renderable, geom::Displacement { 0, 0 }, is_flipped, item.clip);

    // Step 4: Set the uniforms, a slot at a time, and draw.
    program->use();
    program->set(PlaceUniforms {
        .transform = item.transform,
        .workspace_transform = item.window.workspace_transform,
        .center = item.pivot,
        .window_rect = window_rect_of(item.window),
    });
    program->set(ShapeUniforms {
        .size = item.shape_size,
        .alpha = item.window.alpha,
        .corner_radius = item.corner_radius,
    });
    program->set(*item.window.uniforms);
    set_blend(item.blend, item.window.alpha);

    // The quad lives in client memory, which only the default vertex array can draw from.
    glBindVertexArray(0);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glEnableVertexAttribArray(modules::position_location);
    glEnableVertexAttribArray(modules::uv_location);

    // if we fail to load the texture, we need to carry on (part of lp:1629275)
    try
    {
        program->set(PassChain::bind_inputs(
            PassSource { .client = texture.get(), .top_row_first = chained && top_row_first },
            chained));

        for (auto const& p : primitives)
        {
            glVertexAttribPointer(modules::position_location, 3, GL_FLOAT,
                GL_FALSE, sizeof(mgl::Vertex),
                &p.vertices[0].position);
            glVertexAttribPointer(modules::uv_location, 2, GL_FLOAT,
                GL_FALSE, sizeof(mgl::Vertex),
                &p.vertices[0].texcoord);

            glDrawArrays(p.type, 0, p.nvertices);

            texture->add_syncpoint();
        }
    }
    catch (std::exception const&)
    {
    }

    glDisableVertexAttribArray(modules::uv_location);
    glDisableVertexAttribArray(modules::position_location);
}

BorderPass::BorderPass(ProgramCache& programs) :
    programs { programs },
    vertices { make_gl_buffer(GL_ARRAY_BUFFER, border_vertices, sizeof border_vertices, GL_STATIC_DRAW) },
    indices { make_gl_buffer(GL_ELEMENT_ARRAY_BUFFER, border_indices, sizeof border_indices, GL_STATIC_DRAW) },
    vertex_array { make_border_vertex_array(vertices, indices) }
{
}

void BorderPass::draw(BorderItem const& border, WindowParams const& window)
{
    ProgramKey key {
        .place = modules::Place::border,
        .deform = window.geometry_shader_id,
        .effect = { EffectRef::Kind::border_color },
        .shape = modules::Shape::border_ring,
        .output = modules::Output::premultiplied,
    };
    auto const* program = programs.get(key);
    if (!program && key.deform)
    {
        // Better a border that does not follow its window than none at all.
        key.deform.reset();
        program = programs.get(key);
    }
    if (!program)
        return;

    // The unit quad is scaled up to the border and moved into place.
    glm::vec2 const top_left {
        static_cast<float>(border.rect.top_left.x.as_int()),
        static_cast<float>(border.rect.top_left.y.as_int())
    };
    glm::vec2 const size {
        static_cast<float>(border.rect.size.width.as_int()),
        static_cast<float>(border.rect.size.height.as_int())
    };

    program->use();
    program->set(PlaceUniforms {
        .transform = border.transform,
        .workspace_transform = window.workspace_transform,
        .center = top_left + size / 2.f,
        .window_rect = window_rect_of(window),
        .border_transform = glm::scale(
            glm::translate(glm::mat4(1.f), glm::vec3(top_left, 0.f)),
            glm::vec3(size, 1.f)),
    });
    program->set(ShapeUniforms {
        .size = size,
        .alpha = window.alpha,
        .corner_radius = border.radius,
        .border_color = border.color,
        .border_width = border.width,
    });
    program->set(*window.uniforms);

    glEnable(GL_BLEND);
    glBlendFuncSeparate(GL_ONE, GL_ONE_MINUS_SRC_ALPHA,
        GL_ONE, GL_ONE_MINUS_SRC_ALPHA);

    glBindVertexArray(vertex_array);
    glDrawElements(GL_TRIANGLES, static_cast<GLsizei>(std::size(border_indices)), GL_UNSIGNED_INT, nullptr);
    glBindVertexArray(0);
}
