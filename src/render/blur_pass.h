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

/// Blurs what has already been drawn behind a [DrawItem] that asks for it
/// with [DrawItem::blur], so that the item's content can then be drawn over
/// the blurred backdrop.
///
/// For each item, the pass:
///
///  1. works out which parts of the item can be seen through: its content
///     quad, less the opaque region that its client declared;
///  2. copies the part of the bound framebuffer behind those parts into a
///     texture, and blurs it with dual-kawase passes;
///  3. draws the blurred backdrop back in the shape of the content, through a
///     program that is placed, deformed and shaped exactly as the one that the
///     [ContentPass] draws the content with.
///
/// Everything about the blur lives here. The rest of the renderer only decides
/// which items are blurred, and runs the pass before the [ContentPass].
///
/// Must only be used with the renderer's GL context current.
class BlurPass
{
public:
    BlurPass(
        std::shared_ptr<mir::graphics::GLRenderingProvider> gl_interface,
        ProgramCache& programs);
    ~BlurPass();

    /// Call at the start of every frame, before any [draw].
    ///
    /// \param config how every item of the frame is blurred
    /// \param world_to_clip takes a position in screen pixels to clip space
    void begin_frame(BlurConfiguration const& config, glm::mat4 const& world_to_clip);

    /// Blurs the backdrop of \p item into the bound framebuffer. Does nothing
    /// unless the item asks for it.
    ///
    /// The draw and read framebuffers and the viewport are restored afterwards.
    void draw(DrawItem const& item);

private:
    /// A grow-only, linearly filtered render target for one level of the blur.
    struct Level
    {
        glm::ivec2 allocated { 0, 0 };
        TextureHandle texture;
        FramebufferHandle framebuffer;

        void ensure(glm::ivec2 size);
    };

    /// The uniforms of the blur's own effects, which no other program has.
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

    /// A vertex of the quads that the backdrop is drawn back with.
    struct Vertex
    {
        glm::vec3 position;
        glm::vec2 uv;
    };

    /// Builds the down- and upsample programs the first time they are needed.
    ///
    /// \returns false if they cannot be built, which is only tried once
    bool ensure_kawase();

    /// \returns the program that draws the backdrop back for \p key, or the
    ///          same without its geometry shader, or nullptr
    Program const* select(ProgramKey key);

    /// \returns the locations of the blur's own uniforms in \p program,
    ///          looked up (and its backdrop sampler pointed at its unit) the
    ///          first time it is seen
    EffectLocations const& locations_of(Program const& program);

    /// Copies \p region of \p source_framebuffer and blurs it into [levels][0].
    ///
    /// \p region is in framebuffer pixels, with its origin at the bottom left
    /// (see [blur::framebuffer_bounds]).
    ///
    /// \returns the size of the region, which is the valid part of [levels][0]
    glm::ivec2 blur_region(mir::geometry::Rectangle const& region, GLuint source_framebuffer);

    /// Runs one kawase pass from the \p src_size part of \p src into the
    /// \p dst_size part of \p dst.
    void run_kawase(Program const& program, Level const& src, glm::ivec2 src_size, Level const& dst, glm::ivec2 dst_size);

    std::shared_ptr<mir::graphics::GLRenderingProvider> const gl_interface;
    ProgramCache& programs;

    BlurConfiguration config;
    glm::mat4 world_to_clip { 1.f };
    /// Clamped from [config].
    int passes = 0;
    float offset = 0.f;

    std::unique_ptr<Program> down;
    std::unique_ptr<Program> up;
    bool kawase_failed = false;

    std::vector<std::pair<Program const*, EffectLocations>> effect_locations;

    /// One target per level: [0] holds the copied backdrop at full resolution,
    /// and each one after it is half the size of the one before.
    std::vector<Level> levels;

    /// Scratch buffers, reused between draws.
    /// In screen coordinates.
    std::vector<mir::geometry::Rectangle> opaque;
    /// In framebuffer pixels, see [blur_region].
    std::vector<mir::geometry::Rectangle> regions;
    std::vector<Vertex> vertices;
};
}

#endif // MIRACLE_WM_BLUR_PASS_H
