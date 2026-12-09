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

#ifndef MIRACLEWM_SURFACE_TRACKER_H
#define MIRACLEWM_SURFACE_TRACKER_H

#include "shader_uniform.h"

#include <cstdint>
#include <glm/glm.hpp>
#include <mir/scene/surface.h>
#include <miral/window.h>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

namespace miracle
{

class Container;
typedef int RenderDataManagerId;

struct RenderData
{
    RenderDataManagerId id = 0;
    /// The window whose surface this data describes. Holds the surface only
    /// weakly, so it does not extend the surface's lifetime.
    miral::Window window;
    bool needs_outline = false;
    bool is_focused = false;
    glm::mat4 transform = glm::mat4(1.f);
    glm::mat4 workspace_transform = glm::mat4(1.f);
    std::optional<mir::geometry::Rectangle> output_area;
    std::optional<uint8_t> shader_id = std::nullopt;
    /// The per-window geometry shader, if any. See [SamplerRegistry::GeometryEntry].
    std::optional<uint8_t> geometry_shader_id = std::nullopt;
    /// Plugin-owned uniforms handed to every program that draws the window.
    std::vector<ShaderUniform> shader_uniforms = {};
    /// Set while an animation is resizing the window. The renderer then scales
    /// the window's buffer to fit its animated clip area instead of drawing it
    /// at its committed size.
    bool scale_content_to_clip = false;
};

class RenderDataManager
{
public:
    RenderDataManager();
    RenderDataManagerId add(RenderData const&&);
    void remove(RenderDataManagerId id);
    void transform_change(RenderDataManagerId id, glm::mat4 const& transform);
    void workspace_transform_change(RenderDataManagerId id, glm::mat4 const& transform);
    void output_area_change(RenderDataManagerId id, mir::geometry::Rectangle const& area);
    void focus_change(RenderDataManagerId id, bool is_focused);
    void needs_outline_change(RenderDataManagerId id, bool needs_outline);
    void shader_id_change(RenderDataManagerId id, std::optional<uint8_t> shader_id);
    void geometry_shader_id_change(RenderDataManagerId id, std::optional<uint8_t> geometry_shader_id);
    void scale_content_to_clip_change(RenderDataManagerId id, bool scale_content_to_clip);
    /// Set \p uniform, replacing any uniform of the same name.
    ///
    /// \returns false if the uniform is new and the data already has
    ///          [ShaderUniform::max_per_window] uniforms.
    bool shader_uniform_set(RenderDataManagerId id, ShaderUniform const& uniform);
    /// Clear the uniform called \p name, or every uniform if \p name is std::nullopt.
    void shader_uniform_clear(RenderDataManagerId id, std::optional<std::string> const& name);
    /// Reset every RenderData whose shader_id or geometry_shader_id is in \p ids
    /// back to the default (std::nullopt). Used when the shaders are removed (e.g.
    /// on plugin unload).
    void reset_shaders(std::vector<uint8_t> const& ids);
    /// Copies the current render data into \p out and updates \p seen_generation,
    /// or does nothing if no data has changed since \p seen_generation. Callers on
    /// different threads must each provide their own \p seen_generation and \p out.
    void copy_if_changed(uint64_t& seen_generation, std::vector<RenderData>& out);

    /// Marks the shell component \p window (a panel, a launcher, a notification...)
    /// as one that is blurred behind as windows are. Shell components have no
    /// [RenderData] of their own, so they are tracked apart. Adding a window
    /// twice has no further effect.
    void add_blurred_shell_window(miral::Window const& window);
    /// Undoes [add_blurred_shell_window]. Removing a window that is not there
    /// has no effect.
    void remove_blurred_shell_window(miral::Window const& window);
    /// Copies the windows added with [add_blurred_shell_window] into \p out, as
    /// [copy_if_changed] does for the render data.
    void copy_blurred_shell_windows_if_changed(uint64_t& seen_generation, std::vector<miral::Window>& out);

private:
    RenderDataManagerId next_id = 0;
    uint64_t generation = 1;
    std::mutex mutex;
    /// Sorted by ascending id: add() assigns monotonically increasing ids
    /// and remove() preserves order.
    std::vector<RenderData> render_data;
    uint64_t blurred_shell_generation = 1;
    std::vector<miral::Window> blurred_shell_windows;
};

} // miracle

#endif // MIRACLEWM_SURFACE_TRACKER_H
