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

#ifndef MIR_RENDERER_GL_RENDERER_H_
#define MIR_RENDERER_GL_RENDERER_H_

#include "draw_item.h"
#include "mir_version_manager.h"

#include <glm/glm.hpp>
#include <memory>
#include <mir/geometry/rectangle.h>
#include <mir/graphics/renderable.h>
#include <mir/renderer/renderer.h>
#include <vector>

#if __has_include(<mir/graphics/framebuffer_ptr.h>)
#include <mir/graphics/framebuffer_ptr.h>
#define MIRACLE_HAS_FRAMEBUFFER_PTR 1
#endif

namespace mir
{
namespace graphics
{
    class GLRenderingProvider;
}
namespace graphics::gl
{
    class OutputSurface;
    class Texture;
}
}

namespace miracle
{
class BlurPass;
class BorderPass;
class CompositorState;
class Config;
class ContentPass;
class DrawItemResolver;
class FrameUniforms;
class ProgramCache;
class SamplerRegistry;

#ifdef MIRACLE_HAS_FRAMEBUFFER_PTR
using RendererFramebufferPtr = mir::graphics::FramebufferPtr;
#else
using RendererFramebufferPtr = std::unique_ptr<mir::graphics::Framebuffer>;
#endif

/// Draws a frame of the scene onto a single output.
///
/// A frame goes through these steps, in order:
///
///  1. **Frame**: the [FrameUniforms] that every program reads are updated.
///  2. **Resolve**: the [DrawItemResolver] turns the renderables into
///     [DrawItem]s, each of which says exactly how one renderable is drawn.
///  3. **Blur**: the [BlurPass] blurs what is already drawn behind each item
///     that asks for it, so that the item is drawn over a blurred backdrop.
///  4. **Content**: the [ContentPass] draws each item. A multi-pass custom
///     shader runs through a [PassChain] on the way.
///  5. **Border**: the [BorderPass] draws the border of each item that has one.
///  6. **Screen**: the screen shader, if any, runs over the finished frame
///     through another [PassChain] on its way to the output.
///
/// Every program is put together from [shader_modules] by the [ProgramCache].
class Renderer : public mir::renderer::Renderer
{
public:
    Renderer(std::shared_ptr<mir::graphics::GLRenderingProvider> gl_interface,
        std::unique_ptr<mir::graphics::gl::OutputSurface> output,
        std::shared_ptr<Config> const& config,
        std::shared_ptr<CompositorState> const& compositor_state,
        std::shared_ptr<SamplerRegistry> const& sampler_registry);
    ~Renderer() override;

    // These are called with a valid GL context:
    void set_viewport(mir::geometry::Rectangle const& rect) override;
    void set_output_transform(glm::mat2 const&) override;
    auto render(mir::graphics::RenderableList const&) const -> RendererFramebufferPtr override;
    void set_output_filter(MirOutputFilter filter) override;

    // This is called _without_ a GL context:
    void suspend() override;

private:
    void update_gl_viewport();

    // NOTE: The output must come first. Creating it makes the GL context
    // current, which everything that follows relies on to create GL objects.
    class OutputFilter;
    std::unique_ptr<OutputFilter> const output_surface;
    std::unique_ptr<ProgramCache> const programs;
    std::unique_ptr<FrameUniforms> const frame_uniforms;
    std::unique_ptr<DrawItemResolver> const resolver;
    std::unique_ptr<BlurPass> const blur_pass;
    std::unique_ptr<ContentPass> const content_pass;
    std::unique_ptr<BorderPass> const border_pass;

    /// The items of the frame being drawn, reused between frames so that
    /// resolving them costs no allocation in the steady state.
    mutable std::vector<DrawItem> items;

    mir::geometry::Rectangle viewport;
    glm::mat4 screen_to_gl_coords;
    glm::mat4 display_transform;
    enum class OutputRotation
    {
        normal,
        left_90,
        inverted_180,
        right_270
    };
    OutputRotation output_rotation = OutputRotation::normal;
    std::shared_ptr<Config> const config;
    std::shared_ptr<SamplerRegistry> const sampler_registry;
};

}

#endif // MIR_RENDERER_GL_RENDERER_H_
