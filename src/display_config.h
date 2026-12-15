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

#ifndef MIRACLE_DISPLAY_CONFIG_H
#define MIRACLE_DISPLAY_CONFIG_H

#include "mir_version_manager.h"
#include <mir/geometry/point.h>
#include <mir/graphics/display_configuration.h>
#include <miral/output_configuration.h>

#include <mutex>
#include <span>

namespace mir
{
class Server;
}

namespace miracle
{

/// This struct loosely mirrors [mir::graphics::DisplayConfigurationOutput], however,
/// it gets us around a tricky bug where that class could be deinitialized when the
/// program closes, causing us to segfault. This is most likely due to the fact that
/// the graphics platform modules were probably offloaded before we hit the [DisplayConfigStrategy]
/// deconstructor. Such is life.
///
/// At any rate, it is useful to have this struct in our control, so that is where we
/// will keep it for now.
struct OutputConfigDetails
{
    std::string name;
    int id = 0;
    mir::graphics::DisplayConfigurationCardId card_id;
    mir::geometry::Size physical_size_mm;
    mir::geometry::Point position;
    double scale = 1.0;
    MirOrientation orientation = mir_orientation_normal;
    mir::graphics::DisplayConfigurationLogicalGroupId group_id;
    std::vector<mir::graphics::DisplayConfigurationMode> modes;
    std::optional<size_t> current_mode_index;
    /// Whether a display is physically attached to this output. A disconnected output is gone,
    /// while an output that is connected but not [used] is simply switched off.
    bool connected = false;
    bool used = false;
    MirPowerMode power_mode = mir_power_mode_off;
    MirPixelFormat current_format = mir_pixel_format_invalid;
    bool is_primary = false;
    mir::graphics::DisplayInfo display_info;
};

typedef std::vector<OutputConfigDetails> OutputConfigDetailList;

/// The user's configuration for a single output, as it is stored in the display
/// configuration file.
struct OutputConfig
{
    bool enabled = false;
    bool primary = false;
    std::string name;
    std::optional<mir::geometry::Point> position;
    std::optional<mir::geometry::Size> size;
    std::optional<double> refresh;
    MirOrientation orientation = mir_orientation_normal;
    float scale = 1.f;
    mir::graphics::DisplayConfigurationLogicalGroupId group_id;
};

/// Implemented by anyone who needs to know about the display configuration that is
/// actually in effect, including the outputs that are switched off. Note that
/// [miral::Output] only ever describes outputs that are enabled, so anything that
/// cares about disabled outputs must listen here instead.
///
/// Listeners are notified from within Mir's display configuration machinery, so they
/// must not synchronously apply a new display configuration from the callback.
class DisplayConfigListener
{
public:
    virtual ~DisplayConfigListener() = default;
    virtual void display_configuration_changed(OutputConfigDetailList const& configuration) = 0;
};

/// The strategy that we hand to [miral::OutputConfiguration]. It holds the user's
/// configuration and applies it to whatever outputs Mir offers us.
class DisplayConfigStrategy : public miral::OutputConfiguration::Strategy
{
public:
    /// Loads the configuration from the default display configuration path, if the file exists.
    DisplayConfigStrategy();
    /// Loads the configuration from [path] if the file exists.
    explicit DisplayConfigStrategy(std::string path);

    void apply_configuration(std::span<mir::graphics::UserDisplayConfigurationOutput> outputs) override;
    void confirm_configuration(std::span<mir::graphics::DisplayConfigurationOutput const> outputs) override;

    [[nodiscard]] std::string path() const;
    void set_path(std::string const& path);

    /// Replaces the configuration with the contents of the file at [path].
    /// Returns false, leaving the configuration untouched, if the file cannot be read.
    bool load_from_file();

    /// Writes the configuration to the file at [path].
    void write();

    /// Returns true if [contents] is exactly what we last wrote to the file. This lets us
    /// ignore the file watch firing in response to our own writes.
    [[nodiscard]] bool is_own_write(std::string const& contents) const;

    [[nodiscard]] std::vector<OutputConfig> configs() const;
    void set_configs(std::vector<OutputConfig> const& configs);
    /// Inserts or replaces each of [changes], matching outputs by name.
    void merge(std::vector<OutputConfig> const& changes);

    /// The configuration that is actually in effect, including outputs that are switched off.
    [[nodiscard]] OutputConfigDetailList configuration() const;

    /// Registers a listener that is notified whenever a display configuration is applied.
    /// The listener is dropped as soon as it expires.
    void register_listener(std::weak_ptr<DisplayConfigListener> const& listener);

private:
    mutable std::mutex mutex;
    std::string path_;
    std::vector<OutputConfig> configs_;
    OutputConfigDetailList cached;
    std::vector<std::weak_ptr<DisplayConfigListener>> listeners;
    std::optional<std::string> last_written;

    void update_cache(OutputConfigDetailList const& details);
    void notify_listeners(OutputConfigDetailList const& details);
    void write_default_if_missing(std::span<mir::graphics::DisplayConfigurationOutput const> outputs);
};

/// Merges [changes] into [strategy]'s configuration (matching outputs by name) and applies
/// the result through [output_configuration]. On success, the result is also written to file.
/// On failure, the previous configuration is kept and false is returned.
/// Must not be called from within a [DisplayConfigListener] callback.
bool apply_display_config_changes(
    miral::OutputConfiguration& output_configuration,
    std::shared_ptr<DisplayConfigStrategy> const& strategy,
    std::vector<OutputConfig> const& changes);

/// Registers the option that names the display configuration file, and reloads and
/// reapplies the file whenever it changes on disk.
class DisplayConfigFileWatcher
{
public:
    DisplayConfigFileWatcher(
        std::shared_ptr<DisplayConfigStrategy> const& strategy,
        miral::OutputConfiguration const& output_configuration);
    void operator()(mir::Server& server) const;

private:
    class Self;
    std::shared_ptr<Self> self;
};

} // miracle

#endif // MIRACLE_DISPLAY_CONFIG_H
