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

#include <cstdint>
#define MIR_LOG_COMPONENT "program_cache"

#include "program_cache.h"
#include "sampler_registry.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <ctime>
#include <glm/gtc/type_ptr.hpp>
#include <mir/log.h>

using namespace miracle;
namespace modules = miracle::shader_modules;

namespace
{
/// The layout of the `Frame` uniform block, which is std140.
struct FrameBlock
{
    glm::mat4 world_to_clip;
    float time;
    float time_of_day;
    float padding[2];
};
static_assert(sizeof(FrameBlock) == 80, "FrameBlock must match the std140 layout of the Frame block");

/// Monotonic anchor captured at process load, shared by every renderer so
/// that `u_time` reads the same on every output.
std::chrono::steady_clock::time_point const g_program_start = std::chrono::steady_clock::now();

float seconds_since_start()
{
    return std::chrono::duration<float>(std::chrono::steady_clock::now() - g_program_start).count();
}

float seconds_since_midnight()
{
    auto const now = std::chrono::system_clock::now();
    std::time_t const tt = std::chrono::system_clock::to_time_t(now);
    std::tm lt {};
    localtime_r(&tt, &lt);
    auto const frac = std::chrono::duration<float>(
        now.time_since_epoch() - std::chrono::floor<std::chrono::seconds>(now.time_since_epoch()))
                          .count();
    return static_cast<float>(lt.tm_hour) * 3600.f
        + static_cast<float>(lt.tm_min) * 60.f
        + static_cast<float>(lt.tm_sec)
        + frac;
}

ProgramHandle build_program(std::string const& vertex, std::string const& fragment, std::string const* geometry)
{
    auto const vertex_shader = compile_gl_shader(GL_VERTEX_SHADER, vertex.c_str());
    auto const fragment_shader = compile_gl_shader(GL_FRAGMENT_SHADER, fragment.c_str());
    if (!geometry)
        return link_gl_program({ vertex_shader, fragment_shader });

    auto const geometry_shader = compile_gl_shader(GL_GEOMETRY_SHADER, geometry->c_str());
    return link_gl_program({ vertex_shader, geometry_shader, fragment_shader });
}

char const* describe(modules::Place place)
{
    switch (place)
    {
    case modules::Place::window:
        return "window";
    case modules::Place::border:
        return "border";
    case modules::Place::fullscreen:
        return "pass";
    }
    return "unknown";
}
}

miracle::CustomUniforms::CustomUniforms(GLuint program_id)
{
    GLint count = 0;
    GLint max_length = 0;
    glGetProgramiv(program_id, GL_ACTIVE_UNIFORMS, &count);
    glGetProgramiv(program_id, GL_ACTIVE_UNIFORM_MAX_LENGTH, &max_length);

    std::string name(static_cast<size_t>(std::max(max_length, 1)), '\0');
    for (GLint i = 0; i < count; ++i)
    {
        GLsizei length = 0;
        GLint size = 0;
        GLenum type = 0;
        glGetActiveUniform(program_id, static_cast<GLuint>(i), static_cast<GLsizei>(name.size()), &length, &size, &type, name.data());
        if (size != 1)
            continue;

        switch (type)
        {
        case GL_FLOAT:
        case GL_FLOAT_VEC2:
        case GL_FLOAT_VEC3:
        case GL_FLOAT_VEC4:
        case GL_INT:
        case GL_FLOAT_MAT4:
            break;
        default:
            continue;
        }

        // Skips the compositor's own uniforms, which a plugin may not set.
        std::string uniform_name(name.data(), static_cast<size_t>(length));
        if (!ShaderUniform::is_valid_name(uniform_name))
            continue;

        auto const location = glGetUniformLocation(program_id, uniform_name.c_str());
        if (location >= 0)
            locations.emplace(std::move(uniform_name), Location { location, type });
    }
}

namespace
{
GLenum gl_type_of(miracle::ShaderUniform::Type type)
{
    using Type = miracle::ShaderUniform::Type;
    switch (type)
    {
    case Type::float1:
        return GL_FLOAT;
    case Type::vec2:
        return GL_FLOAT_VEC2;
    case Type::vec3:
        return GL_FLOAT_VEC3;
    case Type::vec4:
        return GL_FLOAT_VEC4;
    case Type::int1:
        return GL_INT;
    case Type::mat4:
        return GL_FLOAT_MAT4;
    }
    return 0;
}

void set_uniform(GLint location, GLenum type, float const* floats, int32_t integer)
{
    switch (type)
    {
    case GL_FLOAT:
        glUniform1fv(location, 1, floats);
        break;
    case GL_FLOAT_VEC2:
        glUniform2fv(location, 1, floats);
        break;
    case GL_FLOAT_VEC3:
        glUniform3fv(location, 1, floats);
        break;
    case GL_FLOAT_VEC4:
        glUniform4fv(location, 1, floats);
        break;
    case GL_INT:
        glUniform1i(location, integer);
        break;
    case GL_FLOAT_MAT4:
        glUniformMatrix4fv(location, 1, GL_FALSE, floats);
        break;
    default:
        break;
    }
}
}

void miracle::CustomUniforms::upload(std::vector<ShaderUniform> const& uniforms) const
{
    if (uniforms.empty() && uploaded.empty())
        return;

    std::vector<Location> current;
    for (auto const& uniform : uniforms)
    {
        auto const it = locations.find(uniform.name);
        if (it == locations.end())
            continue;

        if (it->second.type != gl_type_of(uniform.type))
        {
            if (mismatched.insert(uniform.name).second)
                mir::log_warning("Shader uniform '%s' was set with a type that the shader does not declare it as", uniform.name.c_str());
            continue;
        }

        set_uniform(it->second.location, it->second.type, uniform.floats.data(), uniform.integer);
        current.push_back(it->second);
    }

    static constexpr std::array<float, 16> zeros = {};
    for (auto const& previous : uploaded)
    {
        auto const still_set = std::any_of(current.begin(), current.end(), [&](Location const& location)
        {
            return location.location == previous.location;
        });
        if (!still_set)
            set_uniform(previous.location, previous.type, zeros.data(), 0);
    }

    uploaded = std::move(current);
}

Program::Program(std::string const& vertex, std::string const& fragment, std::string const* geometry) :
    handle { build_program(vertex, fragment, geometry) },
    transform { glGetUniformLocation(handle, modules::uniforms::transform) },
    workspace_transform { glGetUniformLocation(handle, modules::uniforms::workspace_transform) },
    center { glGetUniformLocation(handle, modules::uniforms::center) },
    window_rect { glGetUniformLocation(handle, modules::uniforms::window_rect) },
    border_transform { glGetUniformLocation(handle, modules::uniforms::border_transform) },
    src_uv { glGetUniformLocation(handle, modules::uniforms::src_uv) },
    original_uv { glGetUniformLocation(handle, modules::uniforms::original_uv) },
    size { glGetUniformLocation(handle, modules::uniforms::size) },
    alpha { glGetUniformLocation(handle, modules::uniforms::alpha) },
    corner_radius { glGetUniformLocation(handle, modules::uniforms::corner_radius) },
    border_color { glGetUniformLocation(handle, modules::uniforms::border_color) },
    border_width { glGetUniformLocation(handle, modules::uniforms::border_width) },
    custom_uniforms { handle }
{
    // Which texture unit a sampler reads never changes, so it is set for good.
    glUseProgram(handle);

    // A client sampler reads the planes of its buffer through `tex`, which is
    // an array when there is more than one. You can reference uniform arrays
    // as tex[0], tex[1], tex[2], … until you hit the end of the array, which
    // will return -1 as the location.
    for (int i = 0; i < 8; ++i)
    {
        auto const name = "tex[" + std::to_string(i) + "]";
        auto const location = glGetUniformLocation(handle, name.c_str());
        if (location >= 0)
            glUniform1i(location, i);
    }

    glUniform1i(glGetUniformLocation(handle, modules::uniforms::src), modules::src_texture_unit);
    glUniform1i(glGetUniformLocation(handle, modules::uniforms::original), modules::original_texture_unit);
}

void Program::use() const
{
    glUseProgram(handle);
}

// NOTE: Setting a uniform at location -1 does nothing, which is what lets a
// program ignore the uniforms of the modules that it does not have.

void Program::set(PlaceUniforms const& uniforms) const
{
    glUniformMatrix4fv(transform, 1, GL_FALSE, glm::value_ptr(uniforms.transform));
    glUniformMatrix4fv(workspace_transform, 1, GL_FALSE, glm::value_ptr(uniforms.workspace_transform));
    glUniform2fv(center, 1, glm::value_ptr(uniforms.center));
    glUniform4fv(window_rect, 1, glm::value_ptr(uniforms.window_rect));
    glUniformMatrix4fv(border_transform, 1, GL_FALSE, glm::value_ptr(uniforms.border_transform));
}

void Program::set(SampleUniforms const& uniforms) const
{
    glUniform4fv(src_uv, 1, glm::value_ptr(uniforms.src_uv));
    glUniform4fv(original_uv, 1, glm::value_ptr(uniforms.original_uv));
}

void Program::set(ShapeUniforms const& uniforms) const
{
    glUniform2fv(size, 1, glm::value_ptr(uniforms.size));
    glUniform1f(alpha, uniforms.alpha);
    glUniform1f(corner_radius, uniforms.corner_radius);
    glUniform4fv(border_color, 1, glm::value_ptr(uniforms.border_color));
    glUniform1f(border_width, uniforms.border_width);
}

void Program::set(std::vector<ShaderUniform> const& uniforms) const
{
    custom_uniforms.upload(uniforms);
}

GLint Program::uniform_location(char const* name) const
{
    return glGetUniformLocation(handle, name);
}

FrameUniforms::FrameUniforms() :
    buffer { make_gl_buffer(GL_UNIFORM_BUFFER, nullptr, sizeof(FrameBlock), GL_DYNAMIC_DRAW) }
{
}

void FrameUniforms::update(glm::mat4 const& world_to_clip) const
{
    FrameBlock const block {
        .world_to_clip = world_to_clip,
        .time = seconds_since_start(),
        .time_of_day = seconds_since_midnight(),
        .padding = { 0.f, 0.f },
    };

    glBindBuffer(GL_UNIFORM_BUFFER, buffer);
    glBufferSubData(GL_UNIFORM_BUFFER, 0, sizeof block, &block);
    glBindBuffer(GL_UNIFORM_BUFFER, 0);

    // Binding points belong to the context, which may not be ours alone.
    glBindBufferBase(GL_UNIFORM_BUFFER, modules::frame_binding, buffer);
}

ProgramCache::ProgramCache(std::shared_ptr<SamplerRegistry> const& sampler_registry) :
    sampler_registry { sampler_registry }
{
}

ProgramCache::~ProgramCache() = default;

mir::graphics::gl::Program& ProgramCache::compile_fragment_shader(
    void const* id,
    char const* extension_fragment,
    char const* fragment_fragment)
{
    /* NOTE: This does not lock the samplers vector as there is one ProgramCache instance
     * per rendering thread.
     */
    for (auto const& [sampler_id, sampler] : samplers)
    {
        if (sampler_id == id)
            return *sampler;
    }

    samplers.emplace_back(id, std::make_unique<ClientSampler>(extension_fragment, fragment_fragment));
    return *samplers.back().second;
}

size_t ProgramCache::effect_pass_count(uint8_t shader_id) const
{
    return sampler_registry->window_shader_pass_count(shader_id).value_or(0);
}

Program const* ProgramCache::get(ProgramKey const& key)
{
    for (auto const& entry : programs)
    {
        if (entry.key == key)
            return entry.program.get();
    }

    // Slot: sample
    modules::FragmentSpec spec;
    spec.sampling = key.sampling;
    spec.shape = key.shape;
    spec.output = key.output;
    if (key.client)
    {
        spec.client_extension = key.client->extension;
        spec.client_sampler = key.client->sampler;
    }

    // Slot: effect. A shader that is no longer registered is not remembered
    // as a failure: there is nothing to build, and looking it up is cheap.
    std::optional<std::string> effect;
    switch (key.effect.kind)
    {
    case EffectRef::Kind::identity:
        break;
    case EffectRef::Kind::border_color:
        spec.effect = modules::border_color_effect();
        break;
    case EffectRef::Kind::builtin:
        spec.effect = key.effect.source;
        break;
    case EffectRef::Kind::custom:
        effect = sampler_registry->window_shader_pass(key.effect.shader_id, key.effect.pass);
        if (!effect)
            return nullptr;
        spec.effect = *effect;
        break;
    }

    // Slot: deform
    std::optional<std::string> geometry;
    if (key.deform)
    {
        auto const body = sampler_registry->geometry_shader_source(*key.deform);
        if (!body)
            return nullptr;
        geometry = modules::geometry_source(*body);
    }

    std::unique_ptr<Program> program;
    try
    {
        // GL shader compilation is *not* threadsafe, and requires external synchronisation
        std::lock_guard lock { compilation_mutex };
        program = std::make_unique<Program>(
            modules::vertex_source(key.place),
            modules::fragment_source(spec),
            geometry ? &*geometry : nullptr);
    }
    catch (std::exception const& e)
    {
        mir::log_warning("Failed to build a %s program (window shader: %d, pass: %d, geometry shader: %d): %s",
            describe(key.place),
            key.effect.kind == EffectRef::Kind::custom ? static_cast<int>(key.effect.shader_id) : -1,
            key.effect.kind == EffectRef::Kind::custom ? static_cast<int>(key.effect.pass) : -1,
            key.deform ? static_cast<int>(*key.deform) : -1,
            e.what());
    }

    programs.push_back({ key, std::move(program) });
    return programs.back().program.get();
}
