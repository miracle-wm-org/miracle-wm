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

#ifndef MIRACLE_WM_BLUR_PASS_H
#define MIRACLE_WM_BLUR_PASS_H

#include "blur_math.h"
#include "draw_item.h"
#include "gl_raii.h"

#include <glm/glm.hpp>
#include <memory>
#include <miracle/cpp/config-cpp.h>
#include <optional>
#include <vector>

namespace mir::graphics
{
class GLRenderingProvider;
}

namespace miracle
{
class Program;
class ProgramCache;
struct ProgramKey;

/// Blurs the backdrop behind each [DrawItem] with [DrawItem::blur] set.
/// Must only be used with the renderer's GL context current.
class BlurPass
{
public:
    BlurPass(
        std::shared_ptr<mir::graphics::GLRenderingProvider> gl_interface,
        ProgramCache& programs);
    ~BlurPass();

    /// \param world_to_clip takes screen pixels to clip space
    void begin_frame(BlurConfiguration const& config, glm::mat4 const& world_to_clip);

    /// Restores the draw and read framebuffers and the viewport afterwards.
    void draw(DrawItem const& item);

private:
    /// A grow-only render target for one level of the blur.
    struct Level
    {
        glm::ivec2 allocated { 0, 0 };
        TextureHandle texture;
        FramebufferHandle framebuffer;

        void ensure(glm::ivec2 size);
    };

    struct EffectLocations
    {
        GLint offset = -1;
        GLint halfpixel = -1;
        GLint backdrop_rect = -1;
        GLint backdrop_uv_max = -1;
        GLint noise = -1;
        GLint brightness = -1;
        GLint saturation = -1;
        GLint ignore_alpha = -1;
    };

    struct Vertex
    {
        glm::vec3 position;
        glm::vec2 uv;
    };

    /// \returns false if the programs cannot be built, which is only tried once
    bool ensure_kawase();

    /// \returns the program for \p key, falling back to one without its
    ///          geometry shader, or nullptr
    Program const* select(ProgramKey key);

    EffectLocations const& locations_of(Program const& program);

    /// Blurs \p region, in framebuffer pixels, into [levels][0].
    ///
    /// \returns the size of the valid part of [levels][0]
    glm::ivec2 blur_region(mir::geometry::Rectangle const& region, GLuint source_framebuffer);

    void run_kawase(Program const& program, Level const& src, glm::ivec2 src_size, Level const& dst, glm::ivec2 dst_size);

    std::shared_ptr<mir::graphics::GLRenderingProvider> const gl_interface;
    ProgramCache& programs;

    BlurConfiguration config;
    glm::mat4 world_to_clip { 1.f };
    int passes = 0;
    float offset = 0.f;

    std::unique_ptr<Program> down;
    std::unique_ptr<Program> up;
    bool kawase_failed = false;

    std::vector<std::pair<Program const*, EffectLocations>> effect_locations;

    /// [0] is full resolution; each level after it is half the size.
    std::vector<Level> levels;

    /// Scratch buffers, reused between draws.
    std::vector<mir::geometry::Rectangle> opaque; // Screen coordinates
    std::vector<mir::geometry::Rectangle> regions; // Framebuffer pixels

    std::vector<Vertex> vertices;
};
}

#endif // MIRACLE_WM_BLUR_PASS_H
