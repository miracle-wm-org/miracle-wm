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
#define MIR_LOG_COMPONENT "GLRenderer"

#include "renderer.h"
#include "blur_pass.h"
#include "compositor_state.h"
#include "config.h"
#include "draw_item_resolver.h"
#include "gl_raii.h"
#include "pass_chain.h"
#include "program_cache.h"
#include "render_passes.h"
#include "sampler_registry.h"
#include "shader_modules.h"

#include <EGL/egl.h>
#include <cmath>
#include <cstdio>
#include <exception>
#include <glm/gtc/matrix_transform.hpp>
#include <mir/graphics/display_sink.h>
#include <mir/graphics/platform.h>
#include <mir/log.h>
#include <mir/renderer/gl/gl_surface.h>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace mg = mir::graphics;
namespace geom = mir::geometry;
using namespace miracle;

namespace
{
/// Screen shaders have no uniforms of their own.
std::vector<ShaderUniform> const no_uniforms;

/// Everything that the renderer draws with is written for OpenGL ES 3.2.
///
/// \throws std::runtime_error if the current context is anything older
void require_gles_3_2()
{
    auto const* const version = reinterpret_cast<char const*>(glGetString(GL_VERSION));

    // e.g. "OpenGL ES 3.2 Mesa 25.2.8"
    int major = 0, minor = 0;
    if (version && std::sscanf(version, "OpenGL ES %d.%d", &major, &minor) == 2
        && (major > 3 || (major == 3 && minor >= 2)))
        return;

    throw std::runtime_error(
        std::string("miracle-wm requires OpenGL ES 3.2 or newer, but the GL version is: ")
        + (version ? version : "(unknown)"));
}

auto make_output_current(std::unique_ptr<mg::gl::OutputSurface> output) -> std::unique_ptr<mg::gl::OutputSurface>
{
    output->make_current();
    require_gles_3_2();
    return output;
}

/// Builds the program for a single pass of a screen shader from the \p effect
/// that a plugin or the user's configuration provided. See [PassChain] for
/// what it has to look like.
std::unique_ptr<Program> build_screen_pass(std::string const& effect)
{
    namespace modules = miracle::shader_modules;
    return std::make_unique<Program>(
        modules::vertex_source(modules::Place::fullscreen),
        modules::fragment_source({
            .sampling = modules::Sampling::textures,
            .effect = effect,
            .shape = modules::Shape::none,
            .output = modules::Output::raw,
        }));
}
}

/// The output that a frame is drawn to.
///
/// When there is a screen shader, the frame is drawn into a texture instead
/// of straight to the output, and the shader's passes are then run over that
/// texture, with the last pass drawing to the output.
class Renderer::OutputFilter : public mg::gl::OutputSurface
{
public:
    // NOTE: This must be called with a current GL context
    explicit OutputFilter(std::unique_ptr<OutputSurface> output) :
        output { std::move(output) },
        texture { make_gl_texture(this->output->size()) },
        framebuffer { make_gl_framebuffer(texture) }
    {
    }

    /// Apply the current screen shader. \p state.passes is a chained multi-pass
    /// shader (see #SamplerRegistry); \p state.generation is used to detect
    /// changes cheaply.
    void set_screen_shader(SamplerRegistry::ScreenShaderState const& state)
    {
        if (state.generation == applied_screen_shader_generation)
            return;

        applied_screen_shader_generation = state.generation;
        next_passes = state.passes.value_or(std::vector<std::string> {});
    }

    void bind() override
    {
        // (Re)compile pending passes before rendering the screen content.
        if (next_passes)
        {
            passes.clear();
            pass_views.clear();
            try
            {
                for (auto const& src : *next_passes)
                    passes.push_back(build_screen_pass(src));
            }
            catch (std::exception const& e)
            {
                mir::log_error("Failed to compile custom output filter: %s", e.what());
                passes.clear();
            }

            for (auto const& pass : passes)
                pass_views.push_back(pass.get());
            next_passes = std::nullopt;
        }

        // Bypass if no filter.
        if (passes.empty())
        {
            output->bind();
            return;
        }

        // Render the screen content into our intermediate texture; commit() then
        // runs the shader pass(es) over it.
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, framebuffer);
    }

    void make_current() override
    {
        output->make_current();
    }

    void release_current() override
    {
        output->release_current();
    }

    auto commit() -> std::unique_ptr<mg::Framebuffer> override
    {
        // Bypass if no filter.
        if (passes.empty())
            return output->commit();

        // `texture` holds the composited screen content. Every pass but the
        // last is drawn off-screen, and the last is drawn to the output.
        PassSource const source { .texture_id = texture };
        auto const size = output->size();
        std::span<Program const* const> const all(pass_views);
        auto const intermediate = chain.run_offscreen(source, all.first(all.size() - 1), size, no_uniforms);

        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
        output->bind(); // restores the output viewport
        {
            // The last pass must overwrite the output, not blend into it.
            ScopedBlendDisable const no_blend;
            PassChain::draw(*all.back(), source, intermediate, size, no_uniforms);
        }

        return output->commit();
    }

    auto size() const -> geom::Size override
    {
        return output->size();
    }

    auto layout() const -> Layout override
    {
        return output->layout();
    }

private:
    std::unique_ptr<mg::gl::OutputSurface> const output;

    /// What the frame is drawn into when there is a screen shader.
    TextureHandle const texture;
    FramebufferHandle const framebuffer;

    /// Pending shader sources awaiting (re)compilation in bind().
    std::optional<std::vector<std::string>> next_passes;

    /// The compiled passes of the screen shader, run in order in commit().
    /// Empty when there is no screen shader.
    std::vector<std::unique_ptr<Program>> passes;
    std::vector<Program const*> pass_views;
    PassChain chain;

    uint64_t applied_screen_shader_generation = ~0ull;
};

Renderer::Renderer(
    std::shared_ptr<mir::graphics::GLRenderingProvider> gl_interface,
    std::unique_ptr<mir::graphics::gl::OutputSurface> output,
    std::shared_ptr<Config> const& config,
    std::shared_ptr<CompositorState> const& compositor_state,
    std::shared_ptr<SamplerRegistry> const& sampler_registry) :
    output_surface { std::make_unique<OutputFilter>(make_output_current(std::move(output))) },
    programs { std::make_unique<ProgramCache>(sampler_registry) },
    frame_uniforms { std::make_unique<FrameUniforms>() },
    resolver { std::make_unique<DrawItemResolver>(config, compositor_state) },
    blur_pass { std::make_unique<BlurPass>(gl_interface, *programs) },
    content_pass { std::make_unique<ContentPass>(std::move(gl_interface), *programs) },
    border_pass { std::make_unique<BorderPass>(*programs) },
    screen_to_gl_coords(1),
    display_transform(1),
    config { config },
    sampler_registry { sampler_registry }
{
    // http://directx.com/2014/06/egl-understanding-eglchooseconfig-then-ignoring-it/
    eglBindAPI(EGL_OPENGL_ES_API);
    EGLDisplay disp = eglGetCurrentDisplay();
    if (disp != EGL_NO_DISPLAY)
    {
        struct
        {
            GLint id;
            char const* label;
        } const eglstrings[] = {
            { EGL_VENDOR,      "EGL vendor"      },
            { EGL_VERSION,     "EGL version"     },
            { EGL_CLIENT_APIS, "EGL client APIs" },
            { EGL_EXTENSIONS,  "EGL extensions"  },
        };
        for (auto& s : eglstrings)
        {
            auto val = eglQueryString(disp, s.id);
            mir::log_info(std::string(s.label) + ": " + (val ? val : ""));
        }
    }

    struct
    {
        GLenum id;
        char const* label;
    } const glstrings[] = {
        { GL_VENDOR,                   "GL vendor"     },
        { GL_RENDERER,                 "GL renderer"   },
        { GL_VERSION,                  "GL version"    },
        { GL_SHADING_LANGUAGE_VERSION, "GLSL version"  },
        { GL_EXTENSIONS,               "GL extensions" },
    };

    for (auto& s : glstrings)
    {
        auto val = reinterpret_cast<char const*>(glGetString(s.id));
        mir::log_info(std::string(s.label) + ": " + (val ? val : ""));
    }

    GLint max_texture_size = 0;
    glGetIntegerv(GL_MAX_TEXTURE_SIZE, &max_texture_size);
    mir::log_info("GL max texture size = %d", max_texture_size);

    GLint rbits = 0, gbits = 0, bbits = 0, abits = 0, dbits = 0, sbits = 0;
    glGetIntegerv(GL_RED_BITS, &rbits);
    glGetIntegerv(GL_GREEN_BITS, &gbits);
    glGetIntegerv(GL_BLUE_BITS, &bbits);
    glGetIntegerv(GL_ALPHA_BITS, &abits);
    glGetIntegerv(GL_DEPTH_BITS, &dbits);
    glGetIntegerv(GL_STENCIL_BITS, &sbits);
    mir::log_info("GL framebuffer bits: RGBA=%d%d%d%d, depth=%d, stencil=%d",
        rbits, gbits, bbits, abits, dbits, sbits);
}

Renderer::~Renderer() = default;

auto Renderer::render(mg::RenderableList const& renderables) const -> RendererFramebufferPtr
{
    output_surface->set_screen_shader(sampler_registry->screen_shader_state());
    output_surface->make_current();
    output_surface->bind();

    // The background is always fully opaque, so only the RGB components are configurable.
    auto const background_color = config->background_color();
    glClearColor(background_color.r, background_color.g, background_color.b, 1.0f);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glClear(GL_COLOR_BUFFER_BIT);

    // Step 1: Hand every program and pass what is the same for the whole frame.
    auto const world_to_clip = display_transform * screen_to_gl_coords;
    frame_uniforms->update(world_to_clip);
    blur_pass->begin_frame(config->blur(), world_to_clip);

    // Step 2: Decide how everything is drawn.
    items.clear();
    resolver->resolve(renderables, viewport, items);

    // Steps 3 to 5: Blur behind each item that asks for it, then draw its
    // content over that, followed by its border.
    for (auto const& item : items)
    {
        if (item.blur)
            blur_pass->draw(item);
        content_pass->draw(item);
        if (item.border)
            border_pass->draw(*item.border, item.window);
    }

    // Step 6: Run the screen shader, if any, and hand the frame to the output.
    auto output = output_surface->commit();

    // Report any GL errors after commit, to catch any *during* commit
    while (auto const gl_error = glGetError())
        mir::log_debug("GL error: %d", gl_error);

    return output;
}

void Renderer::set_viewport(mir::geometry::Rectangle const& rect)
{
    if (rect == viewport)
        return;

    /*
     * Here we provide a 3D perspective projection with a default 30 degrees
     * vertical field of view. This projection matrix is carefully designed
     * such that any vertices at depth z=0 will fit the screen coordinates. So
     * client texels will fit screen pixels perfectly as long as the surface is
     * at depth zero. But if you want to do anything fancy, you can also choose
     * a different depth and it will appear to come out of or go into the
     * screen.
     */
    screen_to_gl_coords = glm::translate(glm::mat4(1.0f), glm::vec3 { -1.0f, 1.0f, 0.0f });

    /*
     * Perspective division is one thing that can't be done in a matrix
     * multiplication. It happens after the matrix multiplications. GL just
     * scales {x,y} by 1/w. So modify the final part of the projection matrix
     * to set w ([3]) to be the incoming z coordinate ([2]).
     */
    screen_to_gl_coords[2][3] = -1.0f;

    float const vertical_fov_degrees = 30.0f;
    float half_height = (float)rect.size.height.as_int() / 2.f;
    float const near = half_height / tanf((float)(vertical_fov_degrees * M_PI / 180.0f) / 2.f);
    float const far = -near;

    screen_to_gl_coords = glm::scale(screen_to_gl_coords,
        glm::vec3 { 2.0f / (float)rect.size.width.as_int(),
            -2.0f / (float)rect.size.height.as_int(),
            2.0f / (near - far) });
    screen_to_gl_coords = glm::translate(screen_to_gl_coords,
        glm::vec3 { -rect.top_left.x.as_int(),
            -rect.top_left.y.as_int(),
            0.0f });

    viewport = rect;
    update_gl_viewport();
}

void Renderer::update_gl_viewport()
{
    output_surface->make_current();
    output_surface->bind();

    /*
     * Letterboxing: Move the glViewport to add black bars in the case that
     * the logical viewport aspect ratio doesn't match the display aspect.

     */
    auto transformed_viewport = display_transform * glm::vec4(viewport.size.width.as_int(), viewport.size.height.as_int(), 0, 1);
    auto viewport_width = fabs(transformed_viewport[0]);
    auto viewport_height = fabs(transformed_viewport[1]);

    auto const output_size = output_surface->size();
    int const output_width = output_size.width.as_value();
    int const output_height = output_size.height.as_value();

    if (viewport_width > 0.0f && viewport_height > 0.0f && output_width > 0 && output_height > 0)
    {
        GLint reduced_width = output_width, reduced_height = output_height;
        // if viewport_aspect_ratio >= output_aspect_ratio
        if (viewport_width * (float)output_height >= (float)output_width * viewport_height)
            reduced_height = (int)((float)output_width * viewport_height / viewport_width);
        else
            reduced_width = (int)((float)output_height * viewport_width / viewport_height);

        GLint offset_x = (output_width - reduced_width) / 2;
        GLint offset_y = (output_height - reduced_height) / 2;

        glViewport(offset_x, offset_y, reduced_width, reduced_height);

        // outline_shader.setViewport(offset_x, offset_y, reduced_width, reduced_height);
    }
}

void Renderer::set_output_transform(glm::mat2 const& t)
{
    auto new_display_transform = glm::mat4(t);

    switch (output_surface->layout())
    {
    case mir::graphics::gl::OutputSurface::Layout::GL:
        break;
    case mir::graphics::gl::OutputSurface::Layout::TopRowFirst:
        // GL is going to render in its own coordinate system, but the OutputSurface
        // wants the output to be the other way up. Get GL to render upside-down instead.
        new_display_transform = glm::mat4 {
            1.0, 0.0, 0.0, 0.0,
            0.0, -1.0, 0.0, 0.0,
            0.0, 0.0, 1.0, 0.0,
            0.0, 0.0, 0.0, 1.0
        } * new_display_transform;
        break;
    }

    // Detect rotation from the 2x2 transform matrix (column-major in glm)
    if (t[0][0] != 0.0f)
        output_rotation = (t[0][0] > 0) ? OutputRotation::normal : OutputRotation::inverted_180;
    else
        output_rotation = (t[1][0] < 0) ? OutputRotation::left_90 : OutputRotation::right_270;

    if (new_display_transform != display_transform)
    {
        display_transform = new_display_transform;
        update_gl_viewport();
    }
}

void Renderer::set_output_filter(MirOutputFilter)
{
}

void Renderer::suspend()
{
    output_surface->release_current();
}
