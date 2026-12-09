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

#ifndef MIRACLE_WM_RENDER_PASSES_H
#define MIRACLE_WM_RENDER_PASSES_H

#include "draw_item.h"
#include "gl_raii.h"
#include "primitive.h"

#include <glm/glm.hpp>
#include <memory>
#include <vector>

namespace mir::graphics
{
class GLRenderingProvider;
}

namespace miracle
{
class PassChain;
class Program;
class ProgramCache;
struct ProgramKey;

/// Draws the content of a [DrawItem] into the bound framebuffer.
class ContentPass
{
public:
    ContentPass(
        std::shared_ptr<mir::graphics::GLRenderingProvider> gl_interface,
        ProgramCache& programs);
    ~ContentPass();

    void draw(DrawItem const& item);

private:
    /// \returns the program for \p key, or the same program without the
    ///          geometry shader if that one cannot be built, or nullptr
    Program const* select(ProgramKey key) const;

    std::shared_ptr<mir::graphics::GLRenderingProvider> const gl_interface;
    ProgramCache& programs;

    /// Runs every pass of a multi-pass custom shader but the last, which is
    /// the one that draws the content into the frame.
    std::unique_ptr<PassChain> const effects;

    /// Scratch buffers, reused between draws.
    std::vector<Program const*> effect_passes;
    std::vector<mir::gl::Primitive> primitives;
};

/// Draws the border of a window into the bound framebuffer.
class BorderPass
{
public:
    explicit BorderPass(ProgramCache& programs);

    void draw(BorderItem const& border, WindowParams const& window);

private:
    ProgramCache& programs;

    /// A unit quad centered on the origin, which is scaled up to the border.
    BufferHandle const vertices;
    BufferHandle const indices;
    VertexArrayHandle const vertex_array;
};
}

#endif // MIRACLE_WM_RENDER_PASSES_H
