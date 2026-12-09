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

#ifndef MIRACLE_WM_SAMPLER_REGISTRY_H
#define MIRACLE_WM_SAMPLER_REGISTRY_H

#include <cstdint>
#include <filesystem>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

namespace miracle
{

class Config;

class SamplerRegistry
{
public:
    struct ScreenShaderState
    {
        std::optional<std::vector<std::string>> passes;
        uint64_t generation;
    };

    explicit SamplerRegistry(std::shared_ptr<Config> config);

    /// Register a per-window fragment shader and return its unique id. Each
    /// element of \p passes defines `vec4 effect(vec2 uv)`; see [PassChain] for
    /// what it can use. Passes are chained (pass i reads pass i-1's output).
    uint8_t register_window_shader(
        std::vector<std::string> passes,
        std::optional<uint32_t> plugin_handle = std::nullopt);

    /// Return the number of passes in the window shader with the given id, or
    /// std::nullopt if no such shader is registered.
    std::optional<size_t> window_shader_pass_count(uint8_t id);

    /// Return the GLSL source for pass \p index of the window shader with the
    /// given id, or std::nullopt if no such shader or pass exists.
    std::optional<std::string> window_shader_pass(uint8_t id, size_t index);

    /// Register a per-window geometry shader and return its unique id.
    uint8_t register_window_geometry_shader(
        std::string source,
        std::optional<uint32_t> plugin_handle = std::nullopt);

    /// Return the GLSL source for the geometry shader with the given id, or
    /// std::nullopt if no such shader is registered.
    std::optional<std::string> geometry_shader_source(uint8_t id);

    /// Remove all shaders (fragment and geometry) registered by the given plugin
    /// and return their ids. Also clears the screen shader if the given plugin
    /// owns it.
    std::vector<uint8_t> remove_shaders_for_plugin(uint32_t plugin_handle);

    /// Set (or, with std::nullopt, clear) the global full-screen shader.
    void set_screen_shader(
        std::optional<std::vector<std::string>> passes,
        std::optional<uint32_t> plugin_handle = std::nullopt);

    /// A snapshot of the current screen shader.
    ScreenShaderState screen_shader_state();

private:
    struct Entry
    {
        uint8_t id;
        std::vector<std::string> passes;

        /// The plugin that registered this shader, if any. Shaders registered
        /// without an owner (e.g. from tests or built-in code) have no handle
        /// and are never removed by a plugin unload.
        std::optional<uint32_t> plugin_handle;
    };

    /// A registered per-window geometry shader. Unlike fragment shaders these
    /// are single-source. The geometry stage runs once between the host's
    /// vertex and fragment stages. `source` is the body of a GLSL ES 3.20
    /// geometry shader; see [shader_modules::geometry_source].
    struct GeometryEntry
    {
        uint8_t id;
        std::string source;
        std::optional<uint32_t> plugin_handle;
    };

    /// Return the window shader entry with the given id, or nullptr.
    ///
    /// Must be called with \p mutex held.
    Entry const* find_entry(uint8_t id) const;

    /// Re-read the config shader file if its path or write time changed.
    ///
    /// Must be called with \p mutex held.
    void refresh_config_screen_shader();

    std::mutex mutex;

    // TODO: This relies on non-local knowledge that Mir internally never
    //  claims identifiers above 1.
    uint8_t next_id = 5;

    std::vector<Entry> entries;
    std::vector<GeometryEntry> geometry_entries;
    std::optional<std::vector<std::string>> screen_shader_passes;
    std::optional<uint32_t> screen_shader_plugin_handle;

    /// Bumped on every change (plugin or config file) so the renderer can
    /// detect (and recompile on) transitions without comparing source strings.
    uint64_t screen_shader_generation = 0;

    /// Fallback screen shader loaded from the config `output_filter.shader_path`.
    /// Reloaded whenever the path or the file's modification time changes.
    std::shared_ptr<Config> const config;
    std::optional<std::string> config_screen_shader_path;
    std::optional<std::filesystem::file_time_type> config_screen_shader_write_time;
    std::optional<std::vector<std::string>> config_screen_shader_passes;
};

} // miracle

#endif // MIRACLE_WM_SAMPLER_REGISTRY_H
