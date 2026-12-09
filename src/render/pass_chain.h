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

#ifndef MIRACLE_WM_PASS_CHAIN_H
#define MIRACLE_WM_PASS_CHAIN_H

#include "gl_raii.h"
#include "program_cache.h"
#include "shader_uniform.h"

#include <mir/geometry/size.h>
#include <optional>
#include <span>
#include <vector>

namespace mir::graphics::gl
{
class Texture;
}

namespace miracle
{
/// An off-screen texture that a pass can draw into.
struct PassTarget
{
    mir::geometry::Size size = { 0, 0 };
    TextureHandle texture;
    FramebufferHandle framebuffer;

    /// Ensures the target is allocated at least as large as \p requested.
    /// Reallocates only when \p requested exceeds the current size.
    void ensure(mir::geometry::Size const& requested);
};

/// The texture that a chain of passes starts from. Every pass can read it
/// with `original(uv)`, and the first pass also reads it with `src(uv)`.
struct PassSource
{
    /// Set when the source is a client buffer, which knows how to bind itself.
    /// A pass that reads it needs a program that samples a client buffer.
    mir::graphics::gl::Texture* client = nullptr;

    /// The texture to bind when [client] is not set.
    GLuint texture_id = 0;

    /// Whether the first row of the texture is its top row, in which case it is
    /// read upside down so that every pass sees it the way GL would.
    bool top_row_first = false;
};

/// The output of a pass that was drawn off-screen.
struct PassResult
{
    GLuint texture_id = 0;

    /// The fraction of the texture that holds the result. Targets only ever
    /// grow, so the texture may be larger than what was drawn into it.
    float u_max = 1.f;
    float v_max = 1.f;
};

/// Runs full-screen shader passes one after the other, feeding the output of
/// each pass to the next.
///
/// A pass is a program whose effect slot holds a shader that a plugin (or the
/// user's configuration) wrote. Every such shader sees the same contract:
///
/// ```glsl
/// vec4 src(vec2 uv);       // the output of the previous pass, or the source for the first pass
/// vec4 original(vec2 uv);  // the source, untouched
/// uniform vec2 u_size;     // the size of what is being drawn, in pixels
/// uniform float u_time;         // seconds since the compositor started
/// uniform float u_time_of_day;  // seconds since local midnight
///
/// vec4 effect(vec2 uv);    // what the shader defines: the color at uv
/// ```
///
/// A shader never sees a sampler, so it works whatever the source is.
class PassChain
{
public:
    /// Runs \p passes in order into off-screen targets owned by the chain.
    ///
    /// The draw framebuffer, viewport and blend state are restored afterwards.
    /// The result is valid until the chain is next run.
    ///
    /// \returns the output of the last pass, or std::nullopt if \p passes is empty
    std::optional<PassResult> run_offscreen(
        PassSource const& source,
        std::span<Program const* const> passes,
        mir::geometry::Size const& size,
        std::vector<ShaderUniform> const& uniforms);

    /// Draws a single \p pass over the whole of the bound framebuffer.
    ///
    /// \param input the output of the previous pass, or std::nullopt when this
    ///        is the first pass and it reads the \p source directly
    static void draw(
        Program const& pass,
        PassSource const& source,
        std::optional<PassResult> const& input,
        mir::geometry::Size const& size,
        std::vector<ShaderUniform> const& uniforms);

    /// Binds the textures that `src` and `original` read.
    ///
    /// \returns the uniforms that go with them, for the program that is
    ///          about to be drawn with
    static SampleUniforms bind_inputs(PassSource const& source, std::optional<PassResult> const& input);

private:
    /// Passes alternate between these, each reading what the last one drew.
    PassTarget targets[2];
};
}

#endif // MIRACLE_WM_PASS_CHAIN_H
