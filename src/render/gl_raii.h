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

#ifndef MIRACLE_GL_RAII_H
#define MIRACLE_GL_RAII_H

#include <GLES3/gl32.h>
#include <initializer_list>
#include <mir/geometry/size.h>
#include <stdexcept>
#include <string>
#include <utility>

namespace miracle
{
/// Owns a single GL object and deletes it when it goes out of scope.
///
/// The GL context that the object was created in must be current whenever a
/// handle is destroyed, reset or assigned over.
template <typename Deleter>
class GLHandle
{
public:
    GLHandle() = default;

    explicit GLHandle(GLuint id) :
        id { id }
    {
    }

    ~GLHandle()
    {
        reset();
    }

    GLHandle(GLHandle const&) = delete;
    GLHandle& operator=(GLHandle const&) = delete;

    GLHandle(GLHandle&& from) noexcept :
        id { std::exchange(from.id, 0) }
    {
    }

    GLHandle& operator=(GLHandle&& from) noexcept
    {
        if (this != &from)
        {
            reset();
            id = std::exchange(from.id, 0);
        }
        return *this;
    }

    /// Deletes the object, if any, leaving the handle empty.
    void reset()
    {
        if (id)
            Deleter {}(std::exchange(id, 0));
    }

    operator GLuint() const
    {
        return id;
    }

private:
    GLuint id = 0;
};

namespace gl_deleters
{
    struct Program
    {
        void operator()(GLuint id) const { glDeleteProgram(id); }
    };

    struct Shader
    {
        void operator()(GLuint id) const { glDeleteShader(id); }
    };

    struct Texture
    {
        void operator()(GLuint id) const { glDeleteTextures(1, &id); }
    };

    struct Framebuffer
    {
        void operator()(GLuint id) const { glDeleteFramebuffers(1, &id); }
    };

    struct Buffer
    {
        void operator()(GLuint id) const { glDeleteBuffers(1, &id); }
    };

    struct VertexArray
    {
        void operator()(GLuint id) const { glDeleteVertexArrays(1, &id); }
    };
}

using ProgramHandle = GLHandle<gl_deleters::Program>;
using ShaderHandle = GLHandle<gl_deleters::Shader>;
using TextureHandle = GLHandle<gl_deleters::Texture>;
using FramebufferHandle = GLHandle<gl_deleters::Framebuffer>;
using BufferHandle = GLHandle<gl_deleters::Buffer>;
using VertexArrayHandle = GLHandle<gl_deleters::VertexArray>;

/// Compiles \p src as a shader of the given \p type.
///
/// \throws std::runtime_error with the compile log on failure
inline ShaderHandle compile_gl_shader(GLenum type, GLchar const* src)
{
    ShaderHandle shader { glCreateShader(type) };
    if (!shader)
        throw std::runtime_error("Failed to create shader");

    glShaderSource(shader, 1, &src, nullptr);
    glCompileShader(shader);
    GLint ok = GL_FALSE;
    glGetShaderiv(shader, GL_COMPILE_STATUS, &ok);
    if (!ok)
    {
        GLchar log[1024] = "(No log info)";
        glGetShaderInfoLog(shader, sizeof log, nullptr, log);
        throw std::runtime_error(std::string("Compile failed: ") + log + " for:\n" + src);
    }
    return shader;
}

/// Links \p shaders into a program. The shaders may be destroyed afterwards.
///
/// \throws std::runtime_error with the link log on failure
inline ProgramHandle link_gl_program(std::initializer_list<GLuint> shaders)
{
    ProgramHandle program { glCreateProgram() };
    if (!program)
        throw std::runtime_error("Failed to create program");

    for (auto const shader : shaders)
        glAttachShader(program, shader);
    glLinkProgram(program);
    GLint ok = GL_FALSE;
    glGetProgramiv(program, GL_LINK_STATUS, &ok);
    if (!ok)
    {
        GLchar log[1024] = "(No log info)";
        glGetProgramInfoLog(program, sizeof log, nullptr, log);
        throw std::runtime_error(std::string("Linking GL shader failed: ") + log);
    }
    return program;
}

/// Creates an RGBA texture of the given \p size with undefined contents.
/// The texture is left bound to GL_TEXTURE_2D on texture unit 0.
inline TextureHandle make_gl_texture(mir::geometry::Size const& size)
{
    GLuint id = 0;
    glGenTextures(1, &id);
    TextureHandle texture { id };
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, texture);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA,
        size.width.as_int(), size.height.as_int(), 0,
        GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    return texture;
}

/// Creates a framebuffer that draws into \p color_texture.
/// The default framebuffer is bound for drawing afterwards.
inline FramebufferHandle make_gl_framebuffer(GLuint color_texture)
{
    GLuint id = 0;
    glGenFramebuffers(1, &id);
    FramebufferHandle framebuffer { id };
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, framebuffer);
    glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, color_texture, 0);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
    return framebuffer;
}

/// Creates a buffer holding \p size bytes of \p data.
/// Nothing is bound to \p target afterwards.
inline BufferHandle make_gl_buffer(GLenum target, void const* data, GLsizeiptr size, GLenum usage)
{
    GLuint id = 0;
    glGenBuffers(1, &id);
    BufferHandle buffer { id };
    glBindBuffer(target, buffer);
    glBufferData(target, size, data, usage);
    glBindBuffer(target, 0);
    return buffer;
}

/// Restores the draw framebuffer and the viewport when it goes out of scope.
class ScopedRenderTarget
{
public:
    ScopedRenderTarget()
    {
        glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &framebuffer);
        glGetIntegerv(GL_VIEWPORT, viewport);
    }

    ~ScopedRenderTarget()
    {
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, static_cast<GLuint>(framebuffer));
        glViewport(viewport[0], viewport[1], viewport[2], viewport[3]);
    }

    ScopedRenderTarget(ScopedRenderTarget const&) = delete;
    ScopedRenderTarget& operator=(ScopedRenderTarget const&) = delete;

private:
    GLint framebuffer = 0;
    GLint viewport[4] = { 0, 0, 0, 0 };
};

/// Disables blending, and enables it again when it goes out of scope if it
/// was enabled to begin with.
class ScopedBlendDisable
{
public:
    ScopedBlendDisable() :
        was_enabled { glIsEnabled(GL_BLEND) }
    {
        glDisable(GL_BLEND);
    }

    ~ScopedBlendDisable()
    {
        if (was_enabled)
            glEnable(GL_BLEND);
    }

    ScopedBlendDisable(ScopedBlendDisable const&) = delete;
    ScopedBlendDisable& operator=(ScopedBlendDisable const&) = delete;

private:
    GLboolean const was_enabled;
};
}

#endif
