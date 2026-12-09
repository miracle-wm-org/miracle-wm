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

#ifndef MIRACLE_WM_PROGRAM_CACHE_H
#define MIRACLE_WM_PROGRAM_CACHE_H

#include "gl_raii.h"
#include "shader_modules.h"
#include "shader_uniform.h"

#include <cstdint>
#include <glm/glm.hpp>
#include <memory>
#include <mir/graphics/program.h>
#include <mir/graphics/program_factory.h>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace miracle
{
class SamplerRegistry;

/// Uploads plugin-owned [ShaderUniform]s to a single program.
///
/// GL keeps uniform values per program, and a program is shared by every window
/// drawn with it. A uniform that one window sets would otherwise leak into the
/// next window drawn with the same program, so [upload] zeroes any uniform that
/// the previous upload set but the current one does not.
class CustomUniforms
{
public:
    explicit CustomUniforms(GLuint program_id);

    /// Upload \p uniforms to the program, which must be in use. Uniforms the
    /// program does not declare, or declares with a different type, are skipped.
    void upload(std::vector<ShaderUniform> const& uniforms) const;

private:
    struct Location
    {
        GLint location;
        GLenum type;
    };

    /// The program's active, non-array uniforms of a type a [ShaderUniform] can hold.
    std::unordered_map<std::string, Location> locations;

    /// The uniforms set by the previous [upload].
    mutable std::vector<Location> uploaded;

    /// Names already warned about, so that a mismatch is only logged once.
    mutable std::unordered_set<std::string> mismatched;
};

/// The uniforms of the place slot. See [shader_modules::Place].
struct PlaceUniforms
{
    /// Applied about [center].
    glm::mat4 transform { 1.f };
    glm::mat4 workspace_transform { 1.f };
    glm::vec2 center { 0.f };
    /// The area that the window is drawn in: its top left corner and its size,
    /// in screen pixels.
    glm::vec4 window_rect { 0.f, 0.f, 1.f, 1.f };
    /// Only read by [shader_modules::Place::border].
    glm::mat4 border_transform { 1.f };
};

/// The uniforms of the sample slot. See [shader_modules::Sampling].
///
/// Each maps a texture coordinate onto the part of a texture that is to be
/// read: xy is a scale and zw an offset.
struct SampleUniforms
{
    glm::vec4 src_uv { 1.f, 1.f, 0.f, 0.f };
    glm::vec4 original_uv { 1.f, 1.f, 0.f, 0.f };
};

/// The uniforms of the shape and output slots. See [shader_modules::Shape].
struct ShapeUniforms
{
    /// The size of the whole of what is drawn, in pixels.
    glm::vec2 size { 0.f };
    float alpha = 1.f;
    float corner_radius = 0.f;
    glm::vec4 border_color { 0.f };
    float border_width = 0.f;
};

/// A linked GL program, put together from [shader_modules].
///
/// Uniforms are set a slot at a time. A program quietly ignores the uniforms
/// of modules that it was not built from.
class Program
{
public:
    /// \throws std::runtime_error with the log if a stage fails to compile or
    ///         the program fails to link
    Program(std::string const& vertex, std::string const& fragment, std::string const* geometry = nullptr);

    /// Makes this the program that is drawn with. Uniforms can only be set
    /// while it is.
    void use() const;

    void set(PlaceUniforms const& uniforms) const;
    void set(SampleUniforms const& uniforms) const;
    void set(ShapeUniforms const& uniforms) const;

    /// Sets the uniforms that a plugin gave to a window.
    void set(std::vector<ShaderUniform> const& uniforms) const;

    /// \returns the location of the uniform \p name, or -1 if the program
    ///          has no such uniform. For the uniforms of a [EffectRef::Kind::builtin]
    ///          effect, which only the pass that owns the effect knows about.
    GLint uniform_location(char const* name) const;

private:
    ProgramHandle const handle;

    GLint transform = -1;
    GLint workspace_transform = -1;
    GLint center = -1;
    GLint window_rect = -1;
    GLint border_transform = -1;
    GLint src_uv = -1;
    GLint original_uv = -1;
    GLint size = -1;
    GLint alpha = -1;
    GLint corner_radius = -1;
    GLint border_color = -1;
    GLint border_width = -1;

    CustomUniforms const custom_uniforms;
};

/// The `Frame` uniform block, which every program reads and which is the same
/// for every draw of a frame.
class FrameUniforms
{
public:
    FrameUniforms();

    /// Call at the start of every frame.
    ///
    /// \param world_to_clip takes a position in screen pixels to clip space
    void update(glm::mat4 const& world_to_clip) const;

private:
    BufferHandle const buffer;
};

/// The sampler that Mir provides for a kind of client buffer. This is what a
/// texture hands back from mir::graphics::gl::Texture::shader. It is not a
/// program by itself: it fills the sample slot of the programs that draw the
/// buffer.
class ClientSampler : public mir::graphics::gl::Program
{
public:
    ClientSampler(std::string extension, std::string sampler) :
        extension { std::move(extension) },
        sampler { std::move(sampler) }
    {
    }

    std::string const extension;
    std::string const sampler;
};

/// The effect slot of a program.
struct EffectRef
{
    enum class Kind
    {
        /// Draws what is sampled, as is.
        identity,
        /// Draws the color of a border.
        border_color,
        /// Draws with the pass [pass] of the registered window shader [shader_id].
        custom,
        /// Draws with [source], an effect that a render pass of the compositor
        /// owns. The pass sets the effect's own uniforms itself.
        builtin
    };

    Kind kind = Kind::identity;
    uint8_t shader_id = 0;
    uint8_t pass = 0;
    /// Only for [Kind::builtin]. Must outlive the cache: a string literal.
    std::string_view source;

    bool operator==(EffectRef const&) const = default;
};

/// Names a program by the module in each of its slots.
struct ProgramKey
{
    shader_modules::Place place = shader_modules::Place::window;
    /// The registered geometry shader that deforms the window, if any.
    std::optional<uint8_t> deform;
    shader_modules::Sampling sampling = shader_modules::Sampling::none;
    /// Required when [sampling] reads a client buffer.
    ClientSampler const* client = nullptr;
    EffectRef effect;
    shader_modules::Shape shape = shader_modules::Shape::none;
    shader_modules::Output output = shader_modules::Output::raw;

    bool operator==(ProgramKey const&) const = default;
};

/// Builds programs on demand, and keeps them.
///
/// There is one cache per renderer, and it must only be used with that
/// renderer's GL context current.
class ProgramCache : public mir::graphics::gl::ProgramFactory
{
public:
    explicit ProgramCache(std::shared_ptr<SamplerRegistry> const& sampler_registry);
    ~ProgramCache() override;

    /// Called by Mir to hand over the sampler for a kind of client buffer.
    ///
    /// \returns a [ClientSampler]
    mir::graphics::gl::Program& compile_fragment_shader(
        void const* id,
        char const* extension_fragment,
        char const* fragment_fragment) override;

    /// \returns the number of passes of the registered window shader
    ///          \p shader_id, or 0 if there is no such shader (any more)
    size_t effect_pass_count(uint8_t shader_id) const;

    /// \returns the program for \p key, or nullptr if it cannot be built: a
    ///          plugin's shader does not compile, or is no longer registered.
    ///          A failure to build is logged once and remembered.
    Program const* get(ProgramKey const& key);

private:
    struct Entry
    {
        ProgramKey key;
        /// Null when the program failed to build, so it is not retried every frame.
        std::unique_ptr<Program> program;
    };

    std::shared_ptr<SamplerRegistry> const sampler_registry;
    std::vector<std::pair<void const*, std::unique_ptr<ClientSampler>>> samplers;
    std::vector<Entry> programs;

    // GL requires us to synchronise multi-threaded access to the shader APIs.
    std::mutex compilation_mutex;
};
}

#endif // MIRACLE_WM_PROGRAM_CACHE_H
