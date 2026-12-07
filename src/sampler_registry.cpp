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

#define MIR_LOG_COMPONENT "sampler_registry"

#include "sampler_registry.h"
#include "config.h"

#include <algorithm>
#include <fstream>
#include <mir/log.h>
#include <sstream>

miracle::SamplerRegistry::SamplerRegistry(std::shared_ptr<Config> config) :
    config { std::move(config) }
{
}

uint8_t miracle::SamplerRegistry::register_window_shader(
    std::vector<std::string> passes,
    std::optional<uint32_t> plugin_handle)
{
    std::lock_guard lock { mutex };
    auto const id = next_id++;
    entries.push_back(Entry { id, std::move(passes), plugin_handle });
    return id;
}

uint8_t miracle::SamplerRegistry::register_window_geometry_shader(
    std::string source,
    std::optional<uint32_t> plugin_handle)
{
    std::lock_guard lock { mutex };
    auto const id = next_id++;
    geometry_entries.push_back(GeometryEntry { id, std::move(source), plugin_handle });
    return id;
}

miracle::SamplerRegistry::Entry const* miracle::SamplerRegistry::find_entry(uint8_t id) const
{
    for (auto const& entry : entries)
    {
        if (entry.id == id)
            return &entry;
    }
    return nullptr;
}

std::optional<size_t> miracle::SamplerRegistry::window_shader_pass_count(uint8_t id)
{
    std::lock_guard lock { mutex };
    if (auto const* entry = find_entry(id))
        return entry->passes.size();
    return std::nullopt;
}

std::optional<std::string> miracle::SamplerRegistry::window_shader_pass(uint8_t id, size_t index)
{
    std::lock_guard lock { mutex };
    auto const* entry = find_entry(id);
    if (!entry || index >= entry->passes.size())
        return std::nullopt;
    return entry->passes[index];
}

std::optional<std::string> miracle::SamplerRegistry::geometry_shader_source(uint8_t id)
{
    std::lock_guard lock { mutex };
    for (auto const& entry : geometry_entries)
    {
        if (entry.id == id)
            return entry.source;
    }
    return std::nullopt;
}

std::vector<uint8_t> miracle::SamplerRegistry::remove_shaders_for_plugin(uint32_t plugin_handle)
{
    std::lock_guard lock { mutex };
    std::vector<uint8_t> removed;
    auto const new_end = std::remove_if(entries.begin(), entries.end(), [&](Entry const& entry)
    {
        if (entry.plugin_handle == plugin_handle)
        {
            removed.push_back(entry.id);
            return true;
        }
        return false;
    });
    entries.erase(new_end, entries.end());

    auto const geometry_end = std::remove_if(geometry_entries.begin(), geometry_entries.end(), [&](GeometryEntry const& entry)
    {
        if (entry.plugin_handle == plugin_handle)
        {
            removed.push_back(entry.id);
            return true;
        }
        return false;
    });
    geometry_entries.erase(geometry_end, geometry_entries.end());

    if (screen_shader_plugin_handle == plugin_handle)
    {
        screen_shader_passes = std::nullopt;
        screen_shader_plugin_handle = std::nullopt;
        ++screen_shader_generation;
    }

    return removed;
}

void miracle::SamplerRegistry::set_screen_shader(
    std::optional<std::vector<std::string>> passes,
    std::optional<uint32_t> plugin_handle)
{
    std::lock_guard lock { mutex };
    screen_shader_passes = std::move(passes);
    screen_shader_plugin_handle = plugin_handle;
    ++screen_shader_generation;
}

miracle::SamplerRegistry::ScreenShaderState miracle::SamplerRegistry::screen_shader_state()
{
    std::lock_guard lock { mutex };
    if (screen_shader_passes)
        return { screen_shader_passes, screen_shader_generation };

    refresh_config_screen_shader();
    return { config_screen_shader_passes, screen_shader_generation };
}

void miracle::SamplerRegistry::refresh_config_screen_shader()
{
    auto const path = config->output_filter().shader_path;
    std::optional<std::filesystem::file_time_type> write_time;
    if (path)
    {
        std::error_code ec;
        auto const t = std::filesystem::last_write_time(*path, ec);
        if (!ec)
            write_time = t;
    }

    if (path == config_screen_shader_path && write_time == config_screen_shader_write_time)
        return;

    config_screen_shader_path = path;
    config_screen_shader_write_time = write_time;
    config_screen_shader_passes = std::nullopt;
    ++screen_shader_generation;

    if (!path || !write_time)
        return;

    std::ifstream file(*path);
    if (!file.is_open())
    {
        mir::log_error("Could not open file: %s", path->c_str());
        return;
    }

    std::stringstream buffer;
    buffer << file.rdbuf();
    config_screen_shader_passes = std::vector<std::string> { buffer.str() };
}
