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

#include "display_config.h"
#include <filesystem>
#include <fstream>
#include <gtest/gtest.h>
#include <mir/graphics/display_configuration.h>
#include <mir/test/doubles/stub_display_configuration.h>
#include <mir_toolkit/common.h>
#include <sstream>

using namespace miracle;
namespace mg = mir::graphics;
namespace mtd = mir::test::doubles;

namespace
{
const std::string config_path = std::filesystem::temp_directory_path() / "miracle_test_display_config.yaml";

void write_display_yaml(std::string const& content)
{
    std::ofstream f(config_path);
    f << content;
}

mtd::StubDisplayConfigurationOutput make_output(int id, std::string const& name, int width, int height)
{
    mtd::StubDisplayConfigurationOutput output(
        mg::DisplayConfigurationOutputId {
            id
    },
        { { { width, height }, 60.0 } },
        { mir_pixel_format_abgr_8888 });
    output.name = name;
    return output;
}

/// Runs [strategy] over [conf] in the same way that miral::OutputConfiguration does.
void apply(DisplayConfigStrategy& strategy, mtd::StubDisplayConfig& conf)
{
    std::vector<mg::UserDisplayConfigurationOutput> outputs;
    conf.for_each_output([&](mg::UserDisplayConfigurationOutput& output)
    {
        outputs.emplace_back(output);
    });
    strategy.apply_configuration(outputs);
}

/// Tells [strategy] that [conf] has been applied, in the same way that miral::OutputConfiguration does.
void confirm(DisplayConfigStrategy& strategy, mtd::StubDisplayConfig const& conf)
{
    std::vector<mg::DisplayConfigurationOutput> outputs;
    conf.for_each_output([&](mg::DisplayConfigurationOutput const& output)
    {
        outputs.push_back(output);
    });
    strategy.confirm_configuration(outputs);
}
}

class DisplayConfigTest : public testing::Test
{
public:
    void TearDown() override
    {
        std::filesystem::remove(config_path);
    }
};

// When a monitor is plugged in that is not in the display config, it should be enabled.
TEST_F(DisplayConfigTest, UnconfiguredMonitorIsEnabled)
{
    write_display_yaml(
        "outputs:\n"
        "  - name: \"HDMI-1\"\n"
        "    enabled: true\n"
        "    position:\n"
        "      x: 0\n"
        "      y: 0\n"
        "    size:\n"
        "      width: 1920\n"
        "      height: 1080\n"
        "    scale: 1\n"
        "    group_id: 0\n"
        "    orientation: normal\n");

    DisplayConfigStrategy config(config_path);
    mtd::StubDisplayConfig display_conf({ make_output(1, "HDMI-1", 1920, 1080),
        make_output(2, "HDMI-2", 1920, 1080) });

    apply(config, display_conf);

    EXPECT_TRUE(display_conf.outputs[1].used);
    EXPECT_EQ(display_conf.outputs[1].power_mode, mir_power_mode_on);
}

// An unconfigured monitor should be placed immediately to the right of the
// rightmost configured monitor.
TEST_F(DisplayConfigTest, UnconfiguredMonitorPlacedAfterConfigured)
{
    write_display_yaml(
        "outputs:\n"
        "  - name: \"HDMI-1\"\n"
        "    enabled: true\n"
        "    position:\n"
        "      x: 0\n"
        "      y: 0\n"
        "    size:\n"
        "      width: 1920\n"
        "      height: 1080\n"
        "    scale: 1\n"
        "    group_id: 0\n"
        "    orientation: normal\n");

    DisplayConfigStrategy config(config_path);
    mtd::StubDisplayConfig display_conf({ make_output(1, "HDMI-1", 1920, 1080),
        make_output(2, "HDMI-2", 1920, 1080) });

    apply(config, display_conf);

    EXPECT_EQ(display_conf.outputs[1].top_left.x.as_int(), 1920);
    EXPECT_EQ(display_conf.outputs[1].top_left.y.as_int(), 0);
}

// Multiple unconfigured monitors should be placed sequentially to the right
// of all configured monitors.
TEST_F(DisplayConfigTest, MultipleUnconfiguredMonitorsPlacedSequentially)
{
    write_display_yaml(
        "outputs:\n"
        "  - name: \"HDMI-1\"\n"
        "    enabled: true\n"
        "    position:\n"
        "      x: 0\n"
        "      y: 0\n"
        "    size:\n"
        "      width: 1920\n"
        "      height: 1080\n"
        "    scale: 1\n"
        "    group_id: 0\n"
        "    orientation: normal\n");

    DisplayConfigStrategy config(config_path);
    mtd::StubDisplayConfig display_conf({
        make_output(1, "HDMI-1", 1920, 1080),
        make_output(2, "HDMI-2", 1920, 1080),
        make_output(3, "HDMI-3", 1920, 1080),
    });

    apply(config, display_conf);

    EXPECT_EQ(display_conf.outputs[1].top_left.x.as_int(), 1920);
    EXPECT_EQ(display_conf.outputs[2].top_left.x.as_int(), 3840);
}

// A configured monitor's position should not be affected by the presence of
// unconfigured monitors.
TEST_F(DisplayConfigTest, ConfiguredMonitorPositionUnaffected)
{
    write_display_yaml(
        "outputs:\n"
        "  - name: \"HDMI-1\"\n"
        "    enabled: true\n"
        "    position:\n"
        "      x: 0\n"
        "      y: 0\n"
        "    size:\n"
        "      width: 1920\n"
        "      height: 1080\n"
        "    scale: 1\n"
        "    group_id: 0\n"
        "    orientation: normal\n");

    DisplayConfigStrategy config(config_path);
    mtd::StubDisplayConfig display_conf({ make_output(1, "HDMI-1", 1920, 1080),
        make_output(2, "HDMI-2", 1920, 1080) });

    apply(config, display_conf);

    EXPECT_TRUE(display_conf.outputs[0].used);
    EXPECT_EQ(display_conf.outputs[0].top_left.x.as_int(), 0);
    EXPECT_EQ(display_conf.outputs[0].top_left.y.as_int(), 0);
}

// An output marked as disabled in the display config should be turned off.
TEST_F(DisplayConfigTest, DisabledMonitorIsTurnedOff)
{
    write_display_yaml(
        "outputs:\n"
        "  - name: \"HDMI-1\"\n"
        "    enabled: true\n"
        "    position:\n"
        "      x: 0\n"
        "      y: 0\n"
        "    size:\n"
        "      width: 1920\n"
        "      height: 1080\n"
        "    scale: 1\n"
        "    group_id: 0\n"
        "    orientation: normal\n"
        "  - name: \"HDMI-2\"\n"
        "    enabled: false\n"
        "    position:\n"
        "      x: 1920\n"
        "      y: 0\n"
        "    size:\n"
        "      width: 1920\n"
        "      height: 1080\n"
        "    scale: 1\n"
        "    group_id: 0\n"
        "    orientation: normal\n");

    DisplayConfigStrategy config(config_path);
    mtd::StubDisplayConfig display_conf({ make_output(1, "HDMI-1", 1920, 1080),
        make_output(2, "HDMI-2", 1920, 1080) });

    apply(config, display_conf);

    EXPECT_TRUE(display_conf.outputs[0].used);
    EXPECT_EQ(display_conf.outputs[0].power_mode, mir_power_mode_on);
    EXPECT_FALSE(display_conf.outputs[1].used);
    EXPECT_EQ(display_conf.outputs[1].power_mode, mir_power_mode_off);
}

// Disabling every output would leave the user with nothing to look at, so the
// request is refused and all outputs stay enabled.
TEST_F(DisplayConfigTest, DisablingEveryMonitorIsRefused)
{
    write_display_yaml(
        "outputs:\n"
        "  - name: \"HDMI-1\"\n"
        "    enabled: false\n"
        "    position:\n"
        "      x: 0\n"
        "      y: 0\n"
        "    size:\n"
        "      width: 1920\n"
        "      height: 1080\n"
        "    scale: 1\n"
        "    group_id: 0\n"
        "    orientation: normal\n"
        "  - name: \"HDMI-2\"\n"
        "    enabled: false\n"
        "    position:\n"
        "      x: 1920\n"
        "      y: 0\n"
        "    size:\n"
        "      width: 1920\n"
        "      height: 1080\n"
        "    scale: 1\n"
        "    group_id: 0\n"
        "    orientation: normal\n");

    DisplayConfigStrategy config(config_path);
    mtd::StubDisplayConfig display_conf({ make_output(1, "HDMI-1", 1920, 1080),
        make_output(2, "HDMI-2", 1920, 1080) });

    apply(config, display_conf);

    EXPECT_TRUE(display_conf.outputs[0].used);
    EXPECT_EQ(display_conf.outputs[0].power_mode, mir_power_mode_on);
    EXPECT_TRUE(display_conf.outputs[1].used);
    EXPECT_EQ(display_conf.outputs[1].power_mode, mir_power_mode_on);
}

namespace
{
class RecordingListener : public DisplayConfigListener
{
public:
    void display_configuration_changed(OutputConfigDetailList const& configuration) override
    {
        last = configuration;
        count++;
    }

    OutputConfigDetailList last;
    int count = 0;
};

std::string const one_enabled_one_disabled = "outputs:\n"
                                             "  - name: \"HDMI-1\"\n"
                                             "    enabled: true\n"
                                             "    position:\n"
                                             "      x: 0\n"
                                             "      y: 0\n"
                                             "    size:\n"
                                             "      width: 1920\n"
                                             "      height: 1080\n"
                                             "    scale: 1\n"
                                             "    group_id: 0\n"
                                             "    orientation: normal\n"
                                             "  - name: \"HDMI-2\"\n"
                                             "    enabled: false\n"
                                             "    position:\n"
                                             "      x: 1920\n"
                                             "      y: 0\n"
                                             "    size:\n"
                                             "      width: 1920\n"
                                             "      height: 1080\n"
                                             "    scale: 1\n"
                                             "    group_id: 0\n"
                                             "    orientation: normal\n";
}

// A disabled output must remain in the snapshot that the wlr-output-management
// extension reads, otherwise its head would be dropped instead of advertised as
// "enabled: 0".
TEST_F(DisplayConfigTest, DisabledMonitorRemainsInTheConfigurationSnapshot)
{
    write_display_yaml(one_enabled_one_disabled);

    DisplayConfigStrategy config(config_path);
    mtd::StubDisplayConfig display_conf({ make_output(1, "HDMI-1", 1920, 1080),
        make_output(2, "HDMI-2", 1920, 1080) });

    apply(config, display_conf);

    auto const configuration = config.configuration();
    ASSERT_EQ(configuration.size(), 2);
    EXPECT_EQ(configuration[0].name, "HDMI-1");
    EXPECT_TRUE(configuration[0].connected);
    EXPECT_TRUE(configuration[0].used);
    EXPECT_EQ(configuration[1].name, "HDMI-2");
    EXPECT_TRUE(configuration[1].connected);
    EXPECT_FALSE(configuration[1].used);
}

// Listeners are told about the configuration, including the disabled outputs.
TEST_F(DisplayConfigTest, ListenersAreNotifiedOfDisabledMonitors)
{
    write_display_yaml(one_enabled_one_disabled);

    DisplayConfigStrategy config(config_path);
    auto const listener = std::make_shared<RecordingListener>();
    config.register_listener(listener);

    mtd::StubDisplayConfig display_conf({ make_output(1, "HDMI-1", 1920, 1080),
        make_output(2, "HDMI-2", 1920, 1080) });

    apply(config, display_conf);
    confirm(config, display_conf);

    EXPECT_GT(listener->count, 0);
    ASSERT_EQ(listener->last.size(), 2);
    EXPECT_TRUE(listener->last[0].used);
    EXPECT_FALSE(listener->last[1].used);
    EXPECT_TRUE(listener->last[1].connected);
}

// Listeners only hear about a configuration once Mir has confirmed that it was applied,
// since a configuration that we produce might still be rejected.
TEST_F(DisplayConfigTest, ListenersAreOnlyNotifiedOnConfirm)
{
    write_display_yaml(one_enabled_one_disabled);

    DisplayConfigStrategy config(config_path);
    auto const listener = std::make_shared<RecordingListener>();
    config.register_listener(listener);
    auto const count_after_register = listener->count;

    mtd::StubDisplayConfig display_conf({ make_output(1, "HDMI-1", 1920, 1080),
        make_output(2, "HDMI-2", 1920, 1080) });

    apply(config, display_conf);
    EXPECT_EQ(listener->count, count_after_register);

    confirm(config, display_conf);
    EXPECT_EQ(listener->count, count_after_register + 1);
}

// Without a configuration file, every connected output is laid out horizontally.
TEST_F(DisplayConfigTest, MissingFileAppliesDefaultLayout)
{
    DisplayConfigStrategy config(config_path);
    mtd::StubDisplayConfig display_conf({ make_output(1, "HDMI-1", 1920, 1080),
        make_output(2, "HDMI-2", 2560, 1440) });

    apply(config, display_conf);

    EXPECT_TRUE(display_conf.outputs[0].used);
    EXPECT_EQ(display_conf.outputs[0].top_left.x.as_int(), 0);
    EXPECT_TRUE(display_conf.outputs[1].used);
    EXPECT_EQ(display_conf.outputs[1].top_left.x.as_int(), 1920);
}

// When the configuration is first confirmed and there is no file, the default configuration
// is written to file and adopted, so that later configurations are built from it.
TEST_F(DisplayConfigTest, ConfirmWritesDefaultConfigurationWhenFileIsMissing)
{
    DisplayConfigStrategy config(config_path);
    mtd::StubDisplayConfig display_conf({ make_output(1, "HDMI-1", 1920, 1080),
        make_output(2, "HDMI-2", 1920, 1080) });

    apply(config, display_conf);
    confirm(config, display_conf);

    ASSERT_TRUE(std::filesystem::exists(config_path));
    auto const configs = config.configs();
    ASSERT_EQ(configs.size(), 2);
    EXPECT_EQ(configs[0].name, "HDMI-1");
    EXPECT_TRUE(configs[0].primary);
    EXPECT_EQ(configs[1].name, "HDMI-2");
    EXPECT_FALSE(configs[1].primary);
    EXPECT_EQ(configs[1].position->x.as_int(), 1920);

    DisplayConfigStrategy reloaded(config_path);
    EXPECT_EQ(reloaded.configs().size(), 2);
}

// An existing configuration file is never overwritten with the defaults.
TEST_F(DisplayConfigTest, ConfirmDoesNotOverwriteExistingFile)
{
    write_display_yaml(one_enabled_one_disabled);

    DisplayConfigStrategy config(config_path);
    mtd::StubDisplayConfig display_conf({ make_output(1, "HDMI-1", 1920, 1080),
        make_output(2, "HDMI-2", 1920, 1080) });

    apply(config, display_conf);
    confirm(config, display_conf);

    std::ifstream file(config_path);
    std::stringstream contents;
    contents << file.rdbuf();
    EXPECT_EQ(contents.str(), one_enabled_one_disabled);
}

// Our own writes to the file are recognized, so that the file watch does not reapply them.
TEST_F(DisplayConfigTest, OwnWritesAreRecognized)
{
    write_display_yaml(one_enabled_one_disabled);

    DisplayConfigStrategy config(config_path);
    EXPECT_FALSE(config.is_own_write(one_enabled_one_disabled));

    auto configs = config.configs();
    configs[1].enabled = true;
    config.set_configs(configs);
    config.write();

    std::ifstream file(config_path);
    std::stringstream contents;
    contents << file.rdbuf();
    EXPECT_TRUE(config.is_own_write(contents.str()));
    EXPECT_FALSE(config.is_own_write(one_enabled_one_disabled));
}
