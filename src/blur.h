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

#ifndef MIRACLE_WM_BLUR_H
#define MIRACLE_WM_BLUR_H

#include "blur_math.h"
#include "program_factory.h"

#include <GLES2/gl2.h>
#include <functional>
#include <glm/glm.hpp>
#include <memory>
#include <miracle/cpp/config-cpp.h>
#include <optional>
#include <vector>

namespace miracle
{

/// Blurs what has already been drawn behind a translucent window.
///
/// [draw] copies the part of the bound framebuffer around the window into a
/// texture, blurs it with dual-kawase passes, and draws the result back in the
/// shape of the window. The window itself is then drawn over it as normal.
///
/// Must be created, used and destroyed with the renderer's GL context current.
class Blur
{
public:
    /// \param sampler_registry where the geometry shaders that windows may be
    ///        deformed by are registered
    explicit Blur(std::shared_ptr<SamplerRegistry> sampler_registry);
    ~Blur();

    Blur(Blur const&) = delete;
    Blur& operator=(Blur const&) = delete;

    /// Where and how the window that the blur sits behind is drawn. The blur is
    /// transformed exactly as the window vertex shader transforms its content.
    struct Window
    {
        /// The window's rectangle in screen coordinates. The rounded corners
        /// are cut from it.
        glm::vec2 top_left;
        glm::vec2 size;
        /// The pivot of [transform], in screen coordinates.
        glm::vec2 center;
        glm::mat4 transform;
        glm::mat4 workspace_transform;
        /// The radius of the window's rounded corners, in screen pixels.
        float corner_radius;
        /// The opacity of the blur, in [0, 1].
        float opacity;
    };

    /// A part of the window to blur behind, in screen coordinates before the
    /// window's transforms.
    struct Area
    {
        glm::vec2 top_left;
        glm::vec2 size;
    };

    /// The window's content, which the blur is cut to: nothing is blurred where
    /// the content is not drawn, or where it is entirely transparent.
    struct Content
    {
        /// The program that the content is drawn with by default, whose sampler
        /// reads the content's buffer whatever its format.
        Program const* program = nullptr;
        /// Binds the content's buffer to the texture units that [program] reads,
        /// from unit zero up.
        std::function<void()> bind;
        /// Where the content is drawn, in the coordinates of the areas.
        blur::ContentMap map;
        /// Whether the content's buffer has an alpha channel. Without one, it
        /// is opaque wherever it is drawn and the buffer is not read.
        bool has_alpha = false;
    };

    /// The geometry shader that the window is deformed by, which deforms the
    /// blur in the same way. See [SamplerRegistry::GeometryEntry].
    struct Geometry
    {
        uint8_t id;
        /// The rectangle that the shader's `v_local` is relative to, in screen
        /// coordinates; the same one that the window's content and border use.
        glm::vec2 window_top_left;
        glm::vec2 window_size;
        /// The plugin-owned uniforms of the window, which the shader may read.
        std::vector<ShaderUniform> const* uniforms = nullptr;
    };

    /// Blurs the backdrop of \p areas of \p window into the framebuffer that is
    /// bound for drawing.
    ///
    /// \param geometry the geometry shader deforming the window, if any. The blur
    ///        is drawn without it if it cannot be built, as the window is.
    /// \param display_transform the output's display transform
    /// \param screen_to_gl_coords the projection from screen coordinates to clip space
    void draw(
        Window const& window,
        Content const& content,
        std::vector<Area> const& areas,
        std::optional<Geometry> const& geometry,
        BlurConfiguration const& config,
        glm::mat4 const& display_transform,
        glm::mat4 const& screen_to_gl_coords);

private:
    /// A grow-only, linearly filtered render target for one level of the blur.
    struct Target
    {
        glm::ivec2 allocated { 0, 0 };
        GLuint texture = 0;
        GLuint framebuffer = 0;

        void ensure(glm::ivec2 size);
        void destroy();
    };

    /// A down- or upsample pass program.
    struct PassProgram
    {
        GLuint id = 0;
        GLint position_attr = -1;
        GLint texcoord_attr = -1;
        GLint tex_uniform = -1;
        GLint halfpixel_uniform = -1;
        GLint offset_uniform = -1;
        GLint uv_max_uniform = -1;

        void link(GLuint vertex, GLuint fragment);
    };

    struct CompositeProgram
    {
        GLuint id = 0;
        /// Whether the program reads the window's content, or stands in for it
        /// with an opaque sampler.
        bool reads_content = false;
        GLint position_attr = -1;
        GLint texcoord_attr = -1;
        GLint screen_to_gl_coords_uniform = -1;
        GLint display_transform_uniform = -1;
        GLint workspace_transform_uniform = -1;
        GLint transform_uniform = -1;
        GLint center_uniform = -1;
        GLint surface_size_uniform = -1;
        GLint corner_radius_uniform = -1;
        GLint opacity_uniform = -1;
        GLint region_origin_uniform = -1;
        GLint texture_size_uniform = -1;
        GLint uv_max_uniform = -1;
        GLint noise_uniform = -1;
        GLint brightness_uniform = -1;
        GLint saturation_uniform = -1;
        GLint content_origin_uniform = -1;
        GLint content_extent_uniform = -1;
        GLint content_lo_uniform = -1;
        GLint content_hi_uniform = -1;
        GLint content_has_alpha_uniform = -1;
        /// Uniforms that only programs with a geometry stage have.
        GLint world_to_clip_uniform = -1;
        GLint window_rect_uniform = -1;
        GLint window_size_uniform = -1;
        std::unique_ptr<CustomUniforms> custom_uniforms;

        /// Takes ownership of \p program and looks up its uniforms.
        void adopt(GLuint program, bool reads_content);
    };

    /// The composite program that reads content drawn with \p content_program
    /// (or no content, if null) and is deformed by the geometry shader
    /// \p geometry_shader_id (or none), built on first use.
    ///
    /// \returns the program, or nullptr if it cannot be built
    CompositeProgram const* composite_for(Program const* content_program, std::optional<uint8_t> geometry_shader_id);

    /// Draws one pass from \p src, whose valid region is \p src_size, into the
    /// valid region \p dst_size of \p dst.
    void run_pass(
        PassProgram const& program,
        Target const& src,
        glm::ivec2 src_size,
        Target const& dst,
        glm::ivec2 dst_size,
        float offset) const;

    /// Copies \p region of \p source_framebuffer and blurs it into [levels][0].
    ///
    /// \returns the size of the region, which is the valid part of [levels][0]
    glm::ivec2 blur_region(blur::PixelRect const& region, GLuint source_framebuffer, int passes, float offset);

    /// Draws \p areas of \p window with the blurred backdrop that [blur_region]
    /// left for \p region, into the bound framebuffer.
    void composite(
        CompositeProgram const& program,
        Window const& window,
        Content const& content,
        std::vector<Area> const& areas,
        std::optional<Geometry> const& geometry,
        blur::PixelRect const& region,
        glm::ivec2 base,
        BlurConfiguration const& config,
        glm::mat4 const& display_transform,
        glm::mat4 const& screen_to_gl_coords);

    PassProgram down;
    PassProgram up;
    std::shared_ptr<SamplerRegistry> const sampler_registry;
    /// Kept to build composite programs as the content programs and geometry
    /// shaders that they combine turn up.
    GLuint const composite_vertex;
    /// Built the first time a window with a geometry shader is blurred, as it
    /// needs an OpenGL ES 3.2 context.
    GLuint geometry_composite_vertex = 0;

    struct CompositeVariant
    {
        /// The id of the content program read, or 0 for none.
        GLuint content_program;
        std::optional<uint8_t> geometry_shader_id;
        /// Null when the program failed to build, so that it is not retried every frame.
        std::unique_ptr<CompositeProgram> program;
    };
    std::vector<CompositeVariant> composite_variants;
    /// Scratch vertex data for [composite], kept to avoid allocating per frame.
    std::vector<GLfloat> positions;
    std::vector<GLfloat> texcoords;
    /// One target per level: [0] holds the copied backdrop at full resolution,
    /// and each one after it half the size of the one before.
    std::vector<Target> levels;
};

}

#endif // MIRACLE_WM_BLUR_H
