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

#define MIR_LOG_COMPONENT "display_config"

#include "display_config.h"

#include "miracle/cpp/config-cpp.h"
#include "output.h"

#include <filesystem>
#include <fstream>
#include <mir/fd.h>
#include <mir/log.h>
#include <mir/main_loop.h>
#include <mir/options/option.h>
#include <mir/server.h>
#include <mutex>
#include <sstream>
#include <sys/inotify.h>
#include <yaml-cpp/yaml.h>

namespace mg = mir::graphics;
namespace geom = mir::geometry;

namespace
{
auto select_mode_index(uint32_t mode_index, std::vector<mg::DisplayConfigurationMode> const& modes) -> std::optional<uint32_t>
{
    if (modes.empty())
        return std::nullopt;

    if (mode_index >= modes.size())
        return 0;

    return mode_index;
}
}

namespace YAML
{
template <>
struct convert<mir::geometry::Point>
{
    static Node encode(const mir::geometry::Point& p)
    {
        Node node;
        node["x"] = p.x.as_int();
        node["y"] = p.y.as_int();
        return node;
    }

    static bool decode(const Node& node, mir::geometry::Point& p)
    {
        if (!node.IsMap() || !node["x"] || !node["y"])
            return false;
        p.x = geom::X { node["x"].as<int>() };
        p.y = geom::Y { node["y"].as<int>() };
        return true;
    }
};

template <>
struct convert<mir::geometry::Size>
{
    static Node encode(const mir::geometry::Size& s)
    {
        Node node;
        node["width"] = s.width.as_int();
        node["height"] = s.height.as_int();
        return node;
    }

    static bool decode(const Node& node, mir::geometry::Size& s)
    {
        if (!node.IsMap() || !node["width"] || !node["height"])
            return false;
        s.width = geom::Width { node["width"].as<int>() };
        s.height = geom::Height { node["height"].as<int>() };
        return true;
    }
};

template <>
struct convert<miracle::OutputConfig>
{
    static Node encode(const miracle::OutputConfig& card)
    {
        Node node;
        node["enabled"] = card.enabled;
        node["name"] = card.name;
        if (card.primary)
            node["primary"] = card.primary;
        if (card.position)
            node["position"] = *card.position;
        if (card.size)
            node["size"] = *card.size;
        if (card.refresh)
            node["refresh"] = *card.refresh;
        switch (card.orientation)
        {
        case mir_orientation_normal:
            node["orientation"] = "normal";
            break;
        case mir_orientation_left:
            node["orientation"] = "left";
            break;
        case mir_orientation_inverted:
            node["orientation"] = "inverted";
            break;
        case mir_orientation_right:
            node["orientation"] = "right";
            break;
        }
        node["scale"] = card.scale;
        node["group_id"] = card.group_id.as_value();
        return node;
    }

    static bool decode(const Node& node, miracle::OutputConfig& card)
    {
        card.name = node["name"].as<std::string>();
        card.enabled = node["enabled"].as<bool>(false);

        if (node["primary"])
            card.primary = node["primary"].as<bool>();
        if (node["position"])
            card.position = node["position"].as<mir::geometry::Point>();
        if (node["size"])
            card.size = node["size"].as<mir::geometry::Size>();
        if (node["refresh"])
            card.refresh = node["refresh"].as<double>();

        if (node["orientation"])
        {
            auto const orientation = node["orientation"].as<std::string>();
            if (orientation == "normal")
                card.orientation = mir_orientation_normal;
            else if (orientation == "left")
                card.orientation = mir_orientation_left;
            else if (orientation == "inverted")
                card.orientation = mir_orientation_inverted;
            else if (orientation == "right")
                card.orientation = mir_orientation_right;
        }

        if (node["scale"])
            card.scale = node["scale"].as<float>(1.f);
        if (node["group_id"])
            card.group_id = mg::DisplayConfigurationLogicalGroupId(node["group_id"].as<int>());
        return true;
    }
};
}

namespace
{
auto constexpr config_file_name_option = "display-config-path";
mg::DisplayConfigurationLogicalGroupId const empty_group_id { 0 };

bool is_usable(auto const& output)
{
    return output.connected && !output.modes.empty();
}

/// Snapshots a single output. Works for both [mg::DisplayConfigurationOutput] and
/// [mg::UserDisplayConfigurationOutput].
miracle::OutputConfigDetails to_details(auto const& output)
{
    miracle::OutputConfigDetails details;
    details.name = output.name;
    details.id = output.id.as_value();
    details.card_id = output.card_id;
    details.physical_size_mm = output.physical_size_mm;
    details.position = output.top_left;
    details.scale = output.scale;
    details.orientation = output.orientation;
    details.group_id = output.logical_group_id;
    details.modes = output.modes;
    details.current_mode_index = select_mode_index(output.current_mode_index, output.modes);
    details.connected = output.connected;
    details.used = output.used;
    details.power_mode = output.power_mode;
    details.current_format = output.current_format;
    auto const primary = output.custom_attribute.find("primary");
    details.is_primary = primary != output.custom_attribute.end() && primary->second == "true";
    details.display_info = output.display_info;
    return details;
}

template <typename OutputT>
miracle::OutputConfigDetailList to_detail_list(std::span<OutputT> outputs)
{
    miracle::OutputConfigDetailList result;
    result.reserve(outputs.size());
    for (auto const& output : outputs)
        result.push_back(to_details(output));
    return result;
}

void apply_default(std::span<mg::UserDisplayConfigurationOutput> outputs)
{
    mir::log_info("Applying default display configuration");
    // By default, we place all displays next to each other horizontally.
    geom::Point position(0, 0);

    for (auto& output : outputs)
    {
        if (!is_usable(output))
        {
            output.used = false;
            output.power_mode = mir_power_mode_off;
            continue;
        }

        output.used = true;
        output.power_mode = mir_power_mode_on;
        output.top_left = position;
        auto const preferred_mode_index { select_mode_index(output.preferred_mode_index, output.modes) };
        output.current_mode_index = preferred_mode_index.value_or(0);
        output.logical_group_id = empty_group_id;
        output.orientation = mir_orientation_normal;
        position.x = geom::X { position.x.as_int() + output.extents().size.width.as_int() };
    }
    mir::log_info("Default display configuration applied");
}

void apply_internal(
    std::span<mg::UserDisplayConfigurationOutput> outputs,
    std::vector<miracle::OutputConfig> const& configs)
{
    auto const find_config = [&](std::string const& name)
    {
        return std::ranges::find_if(configs, [&](miracle::OutputConfig const& card)
        {
            return card.name == name;
        });
    };

    // Pre-pass: find the rightmost right-edge of all configured outputs so that
    // any unconfigured (newly plugged-in) monitors can be placed after them.
    int rightmost_x = 0;
    int enabled_count = 0;
    for (auto const& output : outputs)
    {
        if (!is_usable(output))
            continue;

        auto const config_it = find_config(output.name);
        if (config_it == configs.end())
        {
            // Outputs that we have no configuration for are always enabled.
            enabled_count++;
            continue;
        }

        if (config_it->enabled)
            enabled_count++;

        int x = config_it->position ? config_it->position->x.as_int() : 0;
        int width = 0;
        if (config_it->size)
            width = config_it->size->width.as_int();
        else
        {
            auto const mode_idx = select_mode_index(output.preferred_mode_index, output.modes);
            if (mode_idx)
                width = output.modes[*mode_idx].size.width.as_int();
        }
        rightmost_x = std::max(rightmost_x, x + width);
    }
    int next_unconfigured_x = rightmost_x;

    // Disabling every output would leave the user with no way to interact with the
    // system, so we refuse to honor the request and keep everything enabled instead.
    bool const honor_disabled = enabled_count > 0;
    if (!honor_disabled)
        mir::log_warning("Display configuration would disable every output, so we are refusing to disable any");

    bool has_had_primary = false;
    bool has_applied_any = false;
    for (auto& output : outputs)
    {
        if (!is_usable(output))
        {
            output.used = false;
            output.power_mode = mir_power_mode_off;
            continue;
        }

        auto const config_it = find_config(output.name);
        if (config_it == configs.end())
        {
            output.used = true;
            output.power_mode = mir_power_mode_on;
            output.top_left = geom::Point(next_unconfigured_x, 0);
            auto const preferred_mode_index = select_mode_index(output.preferred_mode_index, output.modes);
            output.current_mode_index = preferred_mode_index.value_or(0);
            output.logical_group_id = empty_group_id;
            output.orientation = mir_orientation_normal;
            next_unconfigured_x += output.extents().size.width.as_int();
            has_applied_any = true;
            mir::log_info("Output '%s' not in display config, enabled at (%d, 0)",
                output.name.c_str(), output.top_left.x.as_int());
            continue;
        }

        mir::log_info("Applying output with name and ID: %s, %d", output.name.c_str(), output.card_id.as_value());
        auto const& card = *config_it;
        if (!card.enabled && honor_disabled)
        {
            mir::log_info("Output '%s' is disabled in the display configuration", output.name.c_str());
            output.used = false;
            output.power_mode = mir_power_mode_off;
            // A deliberate disable counts as an applied configuration, otherwise we would
            // fall back to the default configuration and turn the output straight back on.
            has_applied_any = true;
            continue;
        }

        output.used = true;
        output.power_mode = mir_power_mode_on;
        output.orientation = mir_orientation_normal;

        bool primary = false;
        if (card.primary && !has_had_primary)
        {
            has_had_primary = true;
            primary = true;
        }

        output.custom_attribute["primary"] = primary ? "true" : "false";

        if (card.position)
            output.top_left = card.position.value();
        else
            output.top_left = geom::Point(0, 0);

        mir::log_info("Output position is (%d, %d)", output.top_left.x.as_int(), output.top_left.y.as_int());

        auto const& modes = output.modes;
        auto const preferred_mode_index { select_mode_index(output.preferred_mode_index, modes) };
        output.current_mode_index = preferred_mode_index.value_or(0);

        if (card.size)
        {
            bool matched_mode = false;

            for (uint32_t i = 0; i < modes.size(); i++)
            {
                const auto& [size, vrefresh_hz] = modes[i];
                if (size != card.size.value())
                    continue;

                if (card.refresh.has_value())
                {
                    if (std::abs(card.refresh.value() - vrefresh_hz) < 1.0)
                    {
                        output.current_mode_index = i;
                        matched_mode = true;
                    }
                }
                else if (output.modes[output.current_mode_index].size != card.size.value()
                    || output.modes[output.current_mode_index].vrefresh_hz < card.refresh)
                {
                    output.current_mode_index = i;
                    matched_mode = true;
                }
            }

            if (!matched_mode)
            {
                if (card.refresh.has_value())
                {
                    mir::log_warning("Display config contains unmatched mode: '%dx%d@%2.1f'",
                        card.size.value().width.as_int(), card.size.value().height.as_int(), card.refresh.value());
                }
                else
                {
                    mir::log_warning("Display config contains unmatched mode: '%dx%d'",
                        card.size.value().width.as_int(), card.size.value().height.as_int());
                }
            }
        }

        output.scale = card.scale;
        output.orientation = card.orientation;
        output.logical_group_id = card.group_id;
        has_applied_any = true;
    }

    if (!has_applied_any)
    {
        mir::log_warning("No output configurations were applied, we will apply the default so that the system is usable");
        apply_default(outputs);
    }
}

/// Builds a configuration that lays out every usable output horizontally, which is what
/// we write to file when the user does not have a configuration yet.
std::vector<miracle::OutputConfig> to_output_config_list(std::span<mg::DisplayConfigurationOutput const> outputs)
{
    std::vector<miracle::OutputConfig> result;
    geom::Point position(0, 0);
    bool encountered_first = false;
    for (auto const& output : outputs)
    {
        if (!is_usable(output))
            continue;

        miracle::OutputConfig config;
        config.enabled = true;
        config.primary = !encountered_first;
        config.name = output.name;
        config.position = position;
        position.x = geom::X { position.x.as_int() + output.extents().size.width.as_int() };
        auto const preferred_mode_index { select_mode_index(output.preferred_mode_index, output.modes) };
        auto const& mode = preferred_mode_index
            ? output.modes[*preferred_mode_index]
            : output.modes[0];
        config.size = mode.size;
        config.refresh = mode.vrefresh_hz;
        config.orientation = output.orientation;
        config.scale = output.scale;
        config.group_id = empty_group_id;
        encountered_first = true;
        result.push_back(config);
    }

    return result;
}

std::string serialize(std::vector<miracle::OutputConfig> const& configs)
{
    YAML::Node node;
    for (auto const& config : configs)
        node.push_back(config);

    YAML::Node container;
    container["outputs"] = node;
    std::stringstream stream;
    stream << container;
    return stream.str();
}

std::optional<std::string> read_file(std::string const& path)
{
    std::ifstream file(path);
    if (!file)
        return std::nullopt;

    std::stringstream stream;
    stream << file.rdbuf();
    return stream.str();
}

/// Pushes [strategy]'s configuration through Mir. Returns false if Mir rejects it.
bool reapply(miral::OutputConfiguration& output_configuration, std::shared_ptr<miracle::DisplayConfigStrategy> const& strategy)
{
    try
    {
        mir::log_info("Applying display configuration");
        output_configuration.update_strategy(strategy);
        return true;
    }
    catch (std::exception const& e)
    {
        mir::log_error("Unable to apply display configuration: %s", e.what());
        return false;
    }
}
}

miracle::DisplayConfigStrategy::DisplayConfigStrategy() :
    DisplayConfigStrategy(get_display_config_path())
{
}

miracle::DisplayConfigStrategy::DisplayConfigStrategy(std::string path) :
    path_ { std::move(path) }
{
    load_from_file();
}

void miracle::DisplayConfigStrategy::apply_configuration(std::span<mg::UserDisplayConfigurationOutput> outputs)
{
    auto const current = configs();
    if (current.empty())
        apply_default(outputs);
    else
        apply_internal(outputs, current);

    // miral advises the window manager of new outputs before Mir confirms the configuration,
    // and the window manager reads [configuration()] when it does, so the cache has to be
    // up to date by now. Listeners only hear about the configuration once it is confirmed.
    update_cache(to_detail_list(outputs));
}

void miracle::DisplayConfigStrategy::confirm_configuration(std::span<mg::DisplayConfigurationOutput const> outputs)
{
    auto const details = to_detail_list(outputs);
    update_cache(details);
    write_default_if_missing(outputs);
    notify_listeners(details);
}

std::string miracle::DisplayConfigStrategy::path() const
{
    std::lock_guard lock(mutex);
    return path_;
}

void miracle::DisplayConfigStrategy::set_path(std::string const& path)
{
    std::lock_guard lock(mutex);
    path_ = path;
}

bool miracle::DisplayConfigStrategy::load_from_file()
{
    auto const file_path = path();
    if (!std::filesystem::exists(file_path))
        return false;

    try
    {
        mir::log_info("Loading display configuration from %s", file_path.c_str());
        YAML::Node const node = YAML::LoadFile(file_path);
        if (!node["outputs"])
        {
            mir::log_error("Display configuration file is missing 'outputs' key");
            return false;
        }

        set_configs(node["outputs"].as<std::vector<OutputConfig>>());
        mir::log_info("Display configuration loaded");
        return true;
    }
    catch (const std::exception& e)
    {
        mir::log_error("Exception while loading the display configuration: %s", e.what());
    }
    catch (...)
    {
        mir::log_error("Unknown exception while loading the display configuration");
    }
    return false;
}

void miracle::DisplayConfigStrategy::write()
{
    std::lock_guard lock(mutex);
    auto contents = serialize(configs_);
    std::ofstream output_file(path_);
    output_file << contents;
    last_written = std::move(contents);
}

bool miracle::DisplayConfigStrategy::is_own_write(std::string const& contents) const
{
    std::lock_guard lock(mutex);
    return last_written && *last_written == contents;
}

std::vector<miracle::OutputConfig> miracle::DisplayConfigStrategy::configs() const
{
    std::lock_guard lock(mutex);
    return configs_;
}

void miracle::DisplayConfigStrategy::set_configs(std::vector<OutputConfig> const& configs)
{
    std::lock_guard lock(mutex);
    configs_ = configs;
}

void miracle::DisplayConfigStrategy::merge(std::vector<OutputConfig> const& changes)
{
    std::lock_guard lock(mutex);
    for (auto const& change : changes)
    {
        auto const it = std::ranges::find_if(configs_, [&](OutputConfig const& config)
        {
            return config.name == change.name;
        });

        if (it != configs_.end())
            *it = change;
        else
            configs_.push_back(change);
    }
}

miracle::OutputConfigDetailList miracle::DisplayConfigStrategy::configuration() const
{
    std::lock_guard lock(mutex);
    return cached;
}

void miracle::DisplayConfigStrategy::register_listener(std::weak_ptr<DisplayConfigListener> const& listener)
{
    OutputConfigDetailList current;
    {
        std::lock_guard lock(mutex);
        listeners.push_back(listener);
        current = cached;
    }

    // Bring the new listener up to date with whatever we know right now.
    if (auto const locked = listener.lock())
        locked->display_configuration_changed(current);
}

void miracle::DisplayConfigStrategy::update_cache(OutputConfigDetailList const& details)
{
    std::lock_guard lock(mutex);
    cached = details;
}

void miracle::DisplayConfigStrategy::notify_listeners(OutputConfigDetailList const& details)
{
    std::vector<std::shared_ptr<DisplayConfigListener>> to_notify;
    {
        std::lock_guard lock(mutex);
        std::erase_if(listeners, [](std::weak_ptr<DisplayConfigListener> const& listener)
        {
            return listener.expired();
        });

        for (auto const& listener : listeners)
        {
            if (auto const locked = listener.lock())
                to_notify.push_back(locked);
        }
    }

    // Deliberately outside of the lock: listeners are free to call back into us.
    for (auto const& listener : to_notify)
        listener->display_configuration_changed(details);
}

void miracle::DisplayConfigStrategy::write_default_if_missing(std::span<mg::DisplayConfigurationOutput const> outputs)
{
    auto const file_path = path();
    if (std::filesystem::exists(file_path))
        return;

    auto const defaults = to_output_config_list(outputs);
    if (defaults.empty())
        return;

    mir::log_info("Writing default display configuration to %s", file_path.c_str());
    set_configs(defaults);
    write();
    mir::log_info("Default display configuration written");
}

bool miracle::apply_display_config_changes(
    miral::OutputConfiguration& output_configuration,
    std::shared_ptr<DisplayConfigStrategy> const& strategy,
    std::vector<OutputConfig> const& changes)
{
    auto const previous = strategy->configs();
    strategy->merge(changes);
    if (!reapply(output_configuration, strategy))
    {
        strategy->set_configs(previous);
        return false;
    }

    strategy->write();
    return true;
}

class miracle::DisplayConfigFileWatcher::Self
{
public:
    Self(std::shared_ptr<DisplayConfigStrategy> const& strategy, miral::OutputConfiguration const& output_configuration) :
        strategy { strategy },
        output_configuration { output_configuration }
    {
    }

    ~Self()
    {
        if (main_loop)
            main_loop->unregister_fd_handler(this);
    }

    void watch(std::shared_ptr<mir::MainLoop> const& loop)
    {
        main_loop = loop;
        inotify_fd = mir::Fd { inotify_init1(IN_CLOEXEC) };
        file_watch = inotify_add_watch(inotify_fd, strategy->path().c_str(), IN_MODIFY);

        if (file_watch < 0)
        {
            mir::log_error("Unable to watch the config file.");
            return;
        }

        main_loop->register_fd_handler({ inotify_fd }, this, [this](int)
        {
            size_t constexpr sizeof_inotify_event = sizeof(inotify_event);

            alignas(inotify_event) char buffer[sizeof(inotify_event) + NAME_MAX + 1];

            auto const readsize = read(inotify_fd, buffer, sizeof(buffer));
            if (readsize < static_cast<ssize_t>(sizeof_inotify_event))
            {
                return;
            }

            auto raw_buffer = buffer;
            while (raw_buffer != buffer + readsize)
            {
                auto& event = reinterpret_cast<inotify_event&>(*raw_buffer);
                if (event.mask & IN_MODIFY)
                {
                    on_file_modified();
                }
                if (event.mask & IN_IGNORED)
                {
                    // Some editors do not edit file in place, that causes watch to drop, re-adding it here
                    file_watch = inotify_add_watch(inotify_fd, strategy->path().c_str(), IN_MODIFY);
                }
                raw_buffer += sizeof_inotify_event + event.len;
            }
        });
    }

    std::shared_ptr<DisplayConfigStrategy> const strategy;

private:
    miral::OutputConfiguration output_configuration;
    std::shared_ptr<mir::MainLoop> main_loop;
    mir::Fd inotify_fd;
    int file_watch = 0;

    void on_file_modified()
    {
        auto const contents = read_file(strategy->path());
        if (contents && strategy->is_own_write(*contents))
            return;

        mir::log_info("Display config file has been modified. Trying to reload...");
        if (strategy->load_from_file())
            reapply(output_configuration, strategy);
    }
};

miracle::DisplayConfigFileWatcher::DisplayConfigFileWatcher(
    std::shared_ptr<DisplayConfigStrategy> const& strategy,
    miral::OutputConfiguration const& output_configuration) :
    self { std::make_shared<Self>(strategy, output_configuration) }
{
}

void miracle::DisplayConfigFileWatcher::operator()(mir::Server& server) const
{
    server.add_configuration_option(
        config_file_name_option,
        "File path to the display configuration file for miracle",
        self->strategy->path());

    // Runs once the options are parsed, but before the display is created. The display's
    // initial configuration therefore already reflects the file named on the command line.
    server.add_pre_init_callback([strategy = self->strategy, &server]
    {
        auto const path = server.get_options()->get<std::string>(config_file_name_option);
        if (path == strategy->path())
            return;

        strategy->set_path(path);
        if (!strategy->load_from_file())
            strategy->set_configs({});
    });

    server.add_init_callback([self = self, &server]
    {
        if (auto const main_loop = server.the_main_loop())
            self->watch(main_loop);
        else
            mir::log_warning("Cannot watch for configuration changes because main_loop is not set");
    });
}
