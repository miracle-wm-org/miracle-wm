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

#include "pass_chain.h"

#include <mir/graphics/texture.h>

using namespace miracle;
namespace modules = miracle::shader_modules;

void PassTarget::ensure(mir::geometry::Size const& requested)
{
    if (requested.width.as_int() <= size.width.as_int() && requested.height.as_int() <= size.height.as_int())
        return;

    size = requested;
    texture = make_gl_texture(size);
    framebuffer = make_gl_framebuffer(texture);
}

std::optional<PassResult> PassChain::run_offscreen(
    PassSource const& source,
    std::span<Program const* const> passes,
    mir::geometry::Size const& size,
    std::vector<ShaderUniform> const& uniforms)
{
    if (passes.empty())
        return std::nullopt;

    ScopedRenderTarget const restore_target;
    // A pass must overwrite its target, not blend into it.
    ScopedBlendDisable const no_blend;

    targets[0].ensure(size);
    targets[1].ensure(size);
    glViewport(0, 0, size.width.as_int(), size.height.as_int());

    std::optional<PassResult> result;
    for (size_t i = 0; i < passes.size(); ++i)
    {
        auto const& target = targets[i % 2];
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, target.framebuffer);
        draw(*passes[i], source, result, size, uniforms);

        result = PassResult {
            .texture_id = target.texture,
            .u_max = static_cast<float>(size.width.as_int()) / static_cast<float>(target.size.width.as_int()),
            .v_max = static_cast<float>(size.height.as_int()) / static_cast<float>(target.size.height.as_int()),
        };
    }

    return result;
}

void PassChain::draw(
    Program const& pass,
    PassSource const& source,
    std::optional<PassResult> const& input,
    mir::geometry::Size const& size,
    std::vector<ShaderUniform> const& uniforms)
{
    pass.use();
    pass.set(bind_inputs(source, input));
    pass.set(ShapeUniforms {
        .size = { static_cast<float>(size.width.as_int()), static_cast<float>(size.height.as_int()) },
    });
    pass.set(uniforms);

    // The full-screen triangle is worked out from gl_VertexID alone.
    glDrawArrays(GL_TRIANGLES, 0, 3);
}

SampleUniforms PassChain::bind_inputs(PassSource const& source, std::optional<PassResult> const& input)
{
    // Flips a texture whose first row is its top row.
    glm::vec4 const source_uv = source.top_row_first
        ? glm::vec4 { 1.f, -1.f, 0.f, 1.f }
        : glm::vec4 { 1.f, 1.f, 0.f, 0.f };

    SampleUniforms uniforms;
    uniforms.src_uv = source_uv;
    uniforms.original_uv = source_uv;

    // `original` is always the source. A client buffer binds its planes to
    // the texture units from 0 up, and its sampler reads them from there.
    if (source.client)
    {
        glActiveTexture(GL_TEXTURE0);
        source.client->bind();
    }
    else
    {
        glActiveTexture(GL_TEXTURE0 + modules::original_texture_unit);
        glBindTexture(GL_TEXTURE_2D, source.texture_id);
    }

    // `src` is the output of the previous pass, if there was one. Otherwise it
    // is the source: a client buffer is then read through its own sampler,
    // and anything else through `u_src`.
    if (input)
    {
        glActiveTexture(GL_TEXTURE0 + modules::src_texture_unit);
        glBindTexture(GL_TEXTURE_2D, input->texture_id);

        // Only the part of the previous target that was drawn into is read.
        uniforms.src_uv = { input->u_max, input->v_max, 0.f, 0.f };
    }
    else if (!source.client)
    {
        glActiveTexture(GL_TEXTURE0 + modules::src_texture_unit);
        glBindTexture(GL_TEXTURE_2D, source.texture_id);
    }

    glActiveTexture(GL_TEXTURE0);
    return uniforms;
}
