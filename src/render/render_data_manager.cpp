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

#include "render_data_manager.h"
#include "container.h"
#include <algorithm>
#include <mir/scene/surface.h>

using namespace miracle;

namespace
{
RenderData* find_by_id(std::vector<RenderData>& render_data, RenderDataManagerId id)
{
    auto const it = std::lower_bound(render_data.begin(), render_data.end(), id,
        [](RenderData const& data, RenderDataManagerId id)
    {
        return data.id < id;
    });
    if (it != render_data.end() && it->id == id)
        return &*it;
    return nullptr;
}
}

RenderDataManager::RenderDataManager()
{
    render_data.reserve(48);
}

RenderDataManagerId RenderDataManager::add(RenderData const&& data)
{
    std::lock_guard lock(mutex);
    auto id = next_id++;
    render_data.push_back(data);
    render_data.back().id = id;
    ++generation;
    return id;
}

void RenderDataManager::transform_change(RenderDataManagerId id, glm::mat4 const& transform)
{
    std::lock_guard lock(mutex);
    if (auto* const data = find_by_id(render_data, id))
    {
        data->transform = transform;
        ++generation;
    }
}

void RenderDataManager::workspace_transform_change(RenderDataManagerId id, glm::mat4 const& transform)
{
    std::lock_guard lock(mutex);
    if (auto* const data = find_by_id(render_data, id))
    {
        data->workspace_transform = transform;
        ++generation;
    }
}

void RenderDataManager::output_area_change(RenderDataManagerId id, mir::geometry::Rectangle const& area)
{
    std::lock_guard lock(mutex);
    if (auto* const data = find_by_id(render_data, id))
    {
        data->output_area = area;
        ++generation;
    }
}

void RenderDataManager::focus_change(RenderDataManagerId id, bool is_focused)
{
    std::lock_guard lock(mutex);
    if (auto* const data = find_by_id(render_data, id))
    {
        data->is_focused = is_focused;
        ++generation;
    }
}

void RenderDataManager::needs_outline_change(RenderDataManagerId id, bool needs_outline)
{
    std::lock_guard lock(mutex);
    if (auto* const data = find_by_id(render_data, id))
    {
        data->needs_outline = needs_outline;
        ++generation;
    }
}

void RenderDataManager::shader_id_change(RenderDataManagerId id, std::optional<uint8_t> shader_id)
{
    std::lock_guard lock(mutex);
    if (auto* const data = find_by_id(render_data, id))
    {
        data->shader_id = shader_id;
        ++generation;
    }
}

void RenderDataManager::geometry_shader_id_change(RenderDataManagerId id, std::optional<uint8_t> geometry_shader_id)
{
    std::lock_guard lock(mutex);
    if (auto* const data = find_by_id(render_data, id))
    {
        data->geometry_shader_id = geometry_shader_id;
        ++generation;
    }
}

void RenderDataManager::scale_content_to_clip_change(RenderDataManagerId id, bool scale_content_to_clip)
{
    std::lock_guard lock(mutex);
    if (auto* const data = find_by_id(render_data, id))
    {
        data->scale_content_to_clip = scale_content_to_clip;
        ++generation;
    }
}

bool RenderDataManager::shader_uniform_set(RenderDataManagerId id, ShaderUniform const& uniform)
{
    std::lock_guard lock(mutex);
    auto* const data = find_by_id(render_data, id);
    if (!data)
        return true;

    auto& uniforms = data->shader_uniforms;
    auto const it = std::find_if(uniforms.begin(), uniforms.end(), [&](ShaderUniform const& existing)
    {
        return existing.name == uniform.name;
    });
    if (it != uniforms.end())
        *it = uniform;
    else if (uniforms.size() < ShaderUniform::max_per_window)
        uniforms.push_back(uniform);
    else
        return false;

    ++generation;
    return true;
}

void RenderDataManager::shader_uniform_clear(RenderDataManagerId id, std::optional<std::string> const& name)
{
    std::lock_guard lock(mutex);
    if (auto* const data = find_by_id(render_data, id))
    {
        if (name)
            std::erase_if(data->shader_uniforms, [&](ShaderUniform const& existing)
            {
                return existing.name == *name;
            });
        else
            data->shader_uniforms.clear();
        ++generation;
    }
}

void RenderDataManager::reset_shaders(std::vector<uint8_t> const& ids)
{
    std::lock_guard lock(mutex);
    for (auto& data : render_data)
    {
        if (data.shader_id && std::find(ids.begin(), ids.end(), *data.shader_id) != ids.end())
        {
            data.shader_id = std::nullopt;
            ++generation;
        }
        if (data.geometry_shader_id && std::find(ids.begin(), ids.end(), *data.geometry_shader_id) != ids.end())
        {
            data.geometry_shader_id = std::nullopt;
            ++generation;
        }
    }
}

void RenderDataManager::remove(RenderDataManagerId id)
{
    std::lock_guard lock(mutex);
    auto const it = std::remove_if(render_data.begin(), render_data.end(), [&](RenderData const& data)
    {
        return data.id == id;
    });
    if (it != render_data.end())
    {
        render_data.erase(it, render_data.end());
        ++generation;
    }
}

void RenderDataManager::copy_if_changed(uint64_t& seen_generation, std::vector<RenderData>& out)
{
    std::lock_guard lock(mutex);
    if (seen_generation == generation)
        return;

    seen_generation = generation;
    out = render_data;
}

void RenderDataManager::add_blurred_shell_window(miral::Window const& window)
{
    std::lock_guard lock(mutex);
    if (std::find(blurred_shell_windows.begin(), blurred_shell_windows.end(), window) != blurred_shell_windows.end())
        return;

    blurred_shell_windows.push_back(window);
    ++blurred_shell_generation;
}

void RenderDataManager::remove_blurred_shell_window(miral::Window const& window)
{
    std::lock_guard lock(mutex);
    auto const it = std::find(blurred_shell_windows.begin(), blurred_shell_windows.end(), window);
    if (it == blurred_shell_windows.end())
        return;

    blurred_shell_windows.erase(it);
    ++blurred_shell_generation;
}

void RenderDataManager::copy_blurred_shell_windows_if_changed(uint64_t& seen_generation, std::vector<miral::Window>& out)
{
    std::lock_guard lock(mutex);
    if (seen_generation == blurred_shell_generation)
        return;

    seen_generation = blurred_shell_generation;
    out = blurred_shell_windows;
}
