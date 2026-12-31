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

#include "binding_event.h"
#include "config_observer.h"
#include "display_config.h"
#include "freestyle_window_container.h"
#include "ipc_client.h"
#include "leaf_container.h"
#include "mock_binding_event_listener.h"
#include "output_listener.h"
#include "parent_container.h"
#include "policy.h"
#include "render/sampler_registry.h"
#include "shutdown_request.h"
#include "stub_configuration.h"
#include "vertical_display_configuration_policy.h"

#include <linux/input-event-codes.h>
#include <memory>
#include <mir/graphics/default_display_configuration_policy.h>
#include <mir_test_framework/window_management_test_harness.h>
#include <miral/output.h>
#include <xkbcommon/xkbcommon-keysyms.h>

#include <filesystem>
#include <fstream>
#include <gmock/gmock.h>
#include <gtest/gtest.h>
#include <nlohmann/json.hpp>
#include <sys/socket.h>

namespace mg = mir::graphics;

using namespace testing;
using namespace miracle;

class PolicyTest : public mir_test_framework::WindowManagementTestHarness
{
public:
    PolicyTest()
    {
        server.wrap_display_configuration_policy([&](std::shared_ptr<mg::DisplayConfigurationPolicy> const&)
                                                     -> std::shared_ptr<mg::DisplayConfigurationPolicy>
        {
            return std::make_shared<mir::graphics::SideBySideDisplayConfigurationPolicy>();
        });
    }

    void SetUp() override
    {
        launcher(server);
        WindowManagementTestHarness::SetUp();

        // (mattkae): Arbitrary sleep so that we can account for the fact
        // that an initial pointer event will come through and attempt
        // to focus the first workspace.
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }

    miral::ExternalClientLauncher launcher;
    std::shared_ptr<CompositorState> compositor_state = std::make_shared<CompositorState>();
};

class SingleWindowPolicyTest : public PolicyTest
{
public:
    SingleWindowPolicyTest() :
        config_path { std::filesystem::temp_directory_path() / "policy_test.yaml" },
        config { std::make_shared<FilesystemConfiguration>(
            registrar,
            config_path,
            true) }
    {
    }

    ~SingleWindowPolicyTest() override
    {
        std::filesystem::remove(config_path);
    }

    auto get_builder() -> mir_test_framework::WindowManagementPolicyBuilder override
    {
        return [&](miral::WindowManagerTools const& tools)
        {
            return std::make_unique<Policy>(
                tools,
                server,
                launcher,
                config,
                compositor_state,
                std::make_shared<OutputListenerMultiplexer>(),
                std::make_shared<DisplayConfig>(),
                std::make_shared<ConfigObserverRegistrar>(),
                miral::Magnifier(),
                std::make_shared<SamplerRegistry>(config),
                std::make_shared<SessionLockObserverRegistrar>(),
                std::make_shared<ShutdownRequest>());
        };
    }

    auto get_initial_output_configs() -> std::vector<mir::graphics::DisplayConfigurationOutput> override
    {
        return output_configs_from_output_rectangles({
            mir::geometry::Rectangle { { 0, 0 }, { 800, 600 } }
        });
    }

    std::string config_path;
    std::shared_ptr<ConfigObserverRegistrar> registrar = std::make_shared<ConfigObserverRegistrar>();
    std::shared_ptr<Config> config;
};

class DoubleWindowPolicyTest : public PolicyTest
{
public:
    DoubleWindowPolicyTest() :
        config { std::make_shared<test::StubConfiguration>() }
    {
    }

    auto get_builder() -> mir_test_framework::WindowManagementPolicyBuilder override
    {
        return [&](miral::WindowManagerTools const& tools)
        {
            return std::make_unique<Policy>(
                tools,
                server,
                launcher,
                config,
                compositor_state,
                std::make_shared<OutputListenerMultiplexer>(),
                std::make_shared<DisplayConfig>(),
                std::make_shared<ConfigObserverRegistrar>(),
                miral::Magnifier(),
                std::make_shared<SamplerRegistry>(config),
                std::make_shared<SessionLockObserverRegistrar>(),
                std::make_shared<ShutdownRequest>());
        };
    }

    auto get_initial_output_configs() -> std::vector<mir::graphics::DisplayConfigurationOutput> override
    {
        return output_configs_from_output_rectangles({
            mir::geometry::Rectangle { { 0, 0 },   { 800, 600 }  },
            mir::geometry::Rectangle { { 800, 0 }, { 1000, 600 } }
        });
    }

    std::shared_ptr<Config> config;
};

class TripleHorizontalWindowPolicyTest : public PolicyTest
{
public:
    TripleHorizontalWindowPolicyTest() :
        config { std::make_shared<test::StubConfiguration>() }
    {
    }

    auto get_builder() -> mir_test_framework::WindowManagementPolicyBuilder override
    {
        return [&](miral::WindowManagerTools const& tools)
        {
            return std::make_unique<Policy>(
                tools,
                server,
                launcher,
                config,
                compositor_state,
                std::make_shared<OutputListenerMultiplexer>(),
                std::make_shared<DisplayConfig>(),
                std::make_shared<ConfigObserverRegistrar>(),
                miral::Magnifier(),
                std::make_shared<SamplerRegistry>(config),
                std::make_shared<SessionLockObserverRegistrar>(),
                std::make_shared<ShutdownRequest>());
        };
    }

    auto get_initial_output_configs() -> std::vector<mir::graphics::DisplayConfigurationOutput> override
    {
        return output_configs_from_output_rectangles({
            mir::geometry::Rectangle { { 0, 0 },    { 800, 600 }  },
            mir::geometry::Rectangle { { 800, 0 },  { 1000, 600 } },
            mir::geometry::Rectangle { { 1800, 0 }, { 900, 600 }  }
        });
    }

    std::shared_ptr<Config> config;
};

TEST_F(DoubleWindowPolicyTest, DefaultWindowIsTilingWindow)
{
    auto const app = open_application("test");
    miral::WindowSpecification spec;
    auto const window = create_window(app, spec);
    EXPECT_THAT(compositor_state->first_tiling(), Ne(nullptr));
    EXPECT_THAT(compositor_state->first_tiling()->window(), Eq(window));
}

TEST_F(DoubleWindowPolicyTest, CanRemoveOutputWithContainersOnIt)
{
    // Setup: focus the first workspace before we begin
    auto const socket_path = get_socketpath();
    auto const socket_fd = ipc_open_socket(socket_path);
    std::string const focus_payload = "workspace --no-auto-back-and-forth 2";
    uint32_t focus_payload_len = static_cast<uint32_t>(focus_payload.size());
    ipc_single_command(socket_fd, IPC_COMMAND, focus_payload.c_str(), &focus_payload_len);

    auto const app = open_application("test");
    miral::WindowSpecification spec;
    auto const window = create_window(app, spec);
    auto const container = compositor_state->windows()[0].lock();
    EXPECT_THAT(container->get_logical_area(), Eq(mir::geometry::Rectangle {
                                                   { 800,  0   },
                                                   { 1000, 600 }
    }));
    update_outputs(output_configs_from_output_rectangles({
        mir::geometry::Rectangle { { 0, 0 }, { 800, 600 } }
    }));

    EXPECT_THAT(container->get_logical_area(), Eq(mir::geometry::Rectangle {
                                                   { 0,   0   },
                                                   { 800, 600 }
    }));

    update_outputs(output_configs_from_output_rectangles({
        mir::geometry::Rectangle { { 0, 0 },   { 800, 600 }  },
        mir::geometry::Rectangle { { 800, 0 }, { 1000, 600 } }
    }));

    EXPECT_THAT(container->get_logical_area(), Eq(mir::geometry::Rectangle {
                                                   { 0,   0   },
                                                   { 800, 600 }
    }));
    ipc_close_socket(socket_fd);
}

TEST_F(DoubleWindowPolicyTest, CanRemoveAllOutputsAndReAddOne)
{
    // Setup: Create a new window and sanity check that it is on workspace 2
    auto const app = open_application("test");
    miral::WindowSpecification spec;
    auto const window = create_window(app, spec);
    auto const container = compositor_state->windows()[0].lock();
    EXPECT_THAT(container->get_workspace()->num(), Eq(2));

    // Act: Remove all outputs and then re-add a single, smaller output
    update_outputs(output_configs_from_output_rectangles({}));
    update_outputs(output_configs_from_output_rectangles({
        mir::geometry::Rectangle { { 0, 0 }, { 400, 300 } }
    }));

    // Workspace 1 is moved off of the first removed output and focused, which hides
    // workspace 2. Hidden workspaces defer their resize until they are shown again,
    // so navigate back to workspace 2 to apply it.
    auto const socket_path = get_socketpath();
    auto const socket_fd = ipc_open_socket(socket_path);
    std::string const focus_payload = "workspace --no-auto-back-and-forth 2";
    uint32_t focus_payload_len = static_cast<uint32_t>(focus_payload.size());
    ipc_single_command(socket_fd, IPC_COMMAND, focus_payload.c_str(), &focus_payload_len);

    // Expect: that the container fills the new output
    EXPECT_THAT(container->get_logical_area(), Eq(mir::geometry::Rectangle {
                                                   { 0,   0   },
                                                   { 400, 300 }
    }));
    ipc_close_socket(socket_fd);
}

TEST_F(DoubleWindowPolicyTest, ShellWindowWithoutOutputIsPlacedOnFocusedOutput)
{
    // The two outputs declared in DoubleWindowPolicyTest::get_initial_output_configs().
    mir::geometry::Rectangle const left_output_area {
        { 0,   0   },
        { 800, 600 }
    };
    mir::geometry::Rectangle const right_output_area {
        { 800,  0   },
        { 1000, 600 }
    };

    // Mir assigns the output ids, so resolve them from their extents rather than hard-coding.
    auto const output_id_for_area = [&](mir::geometry::Rectangle const& area) -> std::optional<int>
    {
        std::optional<int> result;
        for_each_output([&](miral::Output const& output)
        {
            if (output.extents() == area)
                result = output.id();
        });
        return result;
    };

    // Focus the output whose rectangle contains \p position by moving the pointer into it.
    // Policy::handle_pointer_event focuses whichever output the cursor is over.
    auto const focus_output_at = [&](geom::PointF const& position)
    {
        auto const move_event = mir::events::make_pointer_event(
            0,
            std::chrono::system_clock::now().time_since_epoch(),
            mir_input_event_modifier_none,
            mir_pointer_action_motion,
            MirPointerButtons { 0 },
            position,
            {},
            mir_pointer_axis_source_none,
            {},
            {});
        publish_event(*move_event);
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    };

    // A shell window is one with an exclusive rect / attached edges / attached state and no
    // preferred output. This mirrors a layer-shell panel anchored to the top of the screen.
    auto const create_shell_window = [&](miral::Application const& app)
    {
        miral::WindowSpecification spec;
        spec.state() = mir_window_state_attached;
        spec.attached_edges() = mir_placement_gravity_north;
        spec.exclusive_rect() = mir::geometry::Rectangle {
            { 0,   0  },
            { 800, 20 }
        };
        return create_window(app, spec);
    };

    auto const app = open_application("test");

    // Focus the right (non-default) output, then create a shell window with no preferred output.
    // It should be pinned to the right output.
    focus_output_at(geom::PointF { 900, 100 });
    auto const right_window = create_shell_window(app);
    ASSERT_TRUE(tools().info_for(right_window).has_output_id());
    EXPECT_THAT(tools().info_for(right_window).output_id(), Eq(*output_id_for_area(right_output_area)));

    // Now focus the left output and create another shell window; it should follow the focus.
    focus_output_at(geom::PointF { 100, 100 });
    auto const left_window = create_shell_window(app);
    ASSERT_TRUE(tools().info_for(left_window).has_output_id());
    EXPECT_THAT(tools().info_for(left_window).output_id(), Eq(*output_id_for_area(left_output_area)));
}

TEST_F(SingleWindowPolicyTest, CanMoveContainerToWorkspaceThatDoesntHaveContainers)
{
    {
        // Move to workspace 1
        std::chrono::nanoseconds const event_timestamp = std::chrono::system_clock::now().time_since_epoch();
        MirKeyboardAction const action { mir_keyboard_action_down };
        xkb_keysym_t const keysym { XKB_KEY_1 };
        int const scan_code { KEY_1 };
        MirInputEventModifiers const modifiers { mir_input_event_modifier_meta };
        auto const event = mir::events::make_key_event(
            mir_input_event_type_key,
            event_timestamp,
            action,
            keysym,
            scan_code,
            modifiers);
        publish_event(*event);
    }

    auto const app = open_application("test");
    miral::WindowSpecification spec;
    auto const window1 = create_window(app, spec);
    EXPECT_THAT(compositor_state->focused_container(), Eq(compositor_state->windows().front().lock()));

    {
        // Move to workspace 2
        std::chrono::nanoseconds const event_timestamp = std::chrono::system_clock::now().time_since_epoch();
        MirKeyboardAction const action { mir_keyboard_action_down };
        xkb_keysym_t const keysym { XKB_KEY_2 };
        int const scan_code { KEY_2 };
        MirInputEventModifiers const modifiers { mir_input_event_modifier_meta };
        auto const event = mir::events::make_key_event(
            mir_input_event_type_key,
            event_timestamp,
            action,
            keysym,
            scan_code,
            modifiers);
        publish_event(*event);
    }

    auto const window2 = create_window(app, spec);

    {
        // Move back to workspace 1 (selecting the current workspace again goes back-and-forth)
        std::chrono::nanoseconds const event_timestamp = std::chrono::system_clock::now().time_since_epoch();
        MirKeyboardAction const action { mir_keyboard_action_down };
        xkb_keysym_t const keysym { XKB_KEY_2 };
        int const scan_code { KEY_2 };
        MirInputEventModifiers const modifiers { mir_input_event_modifier_meta };
        auto const event = mir::events::make_key_event(
            mir_input_event_type_key,
            event_timestamp,
            action,
            keysym,
            scan_code,
            modifiers);
        publish_event(*event);
    }

    EXPECT_THAT(compositor_state->focused_container(), Eq(compositor_state->windows().front().lock()));

    {
        // Move the window1 to workspace 2. Keybinds match on keysyms, so holding
        // shift while pressing 2 produces '@' (on a US layout).
        std::chrono::nanoseconds const event_timestamp = std::chrono::system_clock::now().time_since_epoch();
        MirKeyboardAction const action { mir_keyboard_action_down };
        xkb_keysym_t const keysym { XKB_KEY_at };
        int const scan_code { KEY_2 };
        MirInputEventModifiers const modifiers { mir_input_event_modifier_meta | mir_input_event_modifier_shift };
        auto const event = mir::events::make_key_event(
            mir_input_event_type_key,
            event_timestamp,
            action,
            keysym,
            scan_code,
            modifiers);
        publish_event(*event);
    }

    // Expect that all containers are on workspace 2
    for (auto const& container : compositor_state->windows())
    {
        EXPECT_THAT(container.lock()->get_workspace()->num(), Eq(2));
    }
}

TEST_F(SingleWindowPolicyTest, CanFocusWindowOnCursorHover)
{
    // Click-to-focus is the default, so opt into hover focus. Animations are
    // disabled because windows cannot be intersected while they are animating open.
    {
        std::ofstream file(config_path);
        file << "cursor:\n"
                "  focus_mode: hover\n"
                "enable_animations: false\n";
    }
    config->reload();

    auto const app = open_application("test");

    miral::WindowSpecification spec;
    auto const leftWindow = create_window(app, spec);
    auto const rightWindow = create_window(app, spec);

    {
        geom::PointF pointer_position { 50, 50 };

        auto const move_event = mir::events::make_pointer_event(
            0,
            std::chrono::system_clock::now().time_since_epoch(),
            mir_input_event_modifier_none,
            mir_pointer_action_motion,
            MirPointerButtons { 0 },
            pointer_position,
            {},
            mir_pointer_axis_source_none,
            {},
            {});
        publish_event(*move_event);
    }

    EXPECT_THAT(compositor_state->focused_container()->window(), Eq(leftWindow));

    {
        geom::PointF pointer_position { 450, 50 };

        auto const move_event = mir::events::make_pointer_event(
            0,
            std::chrono::system_clock::now().time_since_epoch(),
            mir_input_event_modifier_none,
            mir_pointer_action_motion,
            MirPointerButtons { 0 },
            pointer_position,
            {},
            mir_pointer_axis_source_none,
            {},
            {});
        publish_event(*move_event);
    }

    EXPECT_THAT(compositor_state->focused_container()->window(), Eq(rightWindow));
}

TEST_F(SingleWindowPolicyTest, CanOpenIpcClient)
{
    auto const socket_path = get_socketpath();
    auto const socket_fd = ipc_open_socket(socket_path);
    EXPECT_THAT(socket_fd, Ne(-1));
    ipc_close_socket(socket_fd);
}

TEST_F(SingleWindowPolicyTest, IpcClientNotifiedOnBindingEvent)
{
    // Setup: Open a client and subscribe to binding events
    auto const socket_path = get_socketpath();
    auto const socket_fd = ipc_open_socket(socket_path);
    nlohmann::json payload_json;
    payload_json.push_back("binding");
    auto const payload = to_string(payload_json);
    uint32_t response_len = static_cast<uint32_t>(payload.size());
    ipc_single_command(socket_fd, IPC_SUBSCRIBE, payload.c_str(), &response_len);

    std::this_thread::sleep_for(std::chrono::milliseconds(100));

    auto thread = std::thread([&]()
    {
        ipc_response* reply = ipc_recv_response(socket_fd);
        EXPECT_THAT(reply, Ne(nullptr));

        std::string json_str;
        json_str.assign(reply->payload, reply->size);

        nlohmann::json json = nlohmann::json::parse(json_str);
        EXPECT_THAT(json["change"], Eq("run"));
        EXPECT_THAT(json["binding"]["command"], Eq("select_workspace_2"));
        EXPECT_THAT(json["binding"]["event_state_mask"][0], Eq("meta"));
        EXPECT_THAT(json["binding"]["input_code"], Eq(XKB_KEY_2));
        EXPECT_THAT(json["binding"]["symbol"], Eq("2"));
        EXPECT_THAT(json["binding"]["type"], Eq("keyboard"));
    });

    // Action: issue a key command (e.g. move to workspace 2)
    {
        // Move to workspace 2
        std::chrono::nanoseconds const event_timestamp = std::chrono::system_clock::now().time_since_epoch();
        MirKeyboardAction const action { mir_keyboard_action_down };
        xkb_keysym_t const keysym { XKB_KEY_2 };
        int const scan_code { KEY_2 };
        MirInputEventModifiers const modifiers { mir_input_event_modifier_meta };
        auto const event = mir::events::make_key_event(
            mir_input_event_type_key,
            event_timestamp,
            action,
            keysym,
            scan_code,
            modifiers);
        publish_event(*event);
    }

    thread.join();
    ipc_close_socket(socket_fd);
}

TEST_F(SingleWindowPolicyTest, StartupIpcCommandRunsWhenContainerOpens)
{
    auto const socket_path = get_socketpath();
    auto const socket_fd = ipc_open_socket(socket_path);
    std::string const payload = "for_window [workspace=\"1\"] fullscreen toggle";
    uint32_t payload_len = static_cast<uint32_t>(payload.size());
    ipc_single_command(socket_fd, IPC_COMMAND, payload.c_str(), &payload_len);

    auto const app = open_application("test");
    miral::WindowSpecification const spec;
    auto const window = create_window(app, spec);
    EXPECT_THAT(tools().info_for(window).state(), Eq(mir_window_state_fullscreen));
    ipc_close_socket(socket_fd);
}

TEST_F(SingleWindowPolicyTest, MoveContainerToMark)
{
    // Open up the connection
    auto const socket_path = get_socketpath();
    auto const socket_fd = ipc_open_socket(socket_path);

    // Open a first window and mark it
    auto const app = open_application("test");
    miral::WindowSpecification const spec;
    auto const windowA = create_window(app, spec);
    std::string const mark_payload = "mark meow";
    uint32_t mark_payload_len = static_cast<uint32_t>(mark_payload.size());
    ipc_single_command(socket_fd, IPC_COMMAND, mark_payload.c_str(), &mark_payload_len);

    // Open a second and third window
    auto const windowB = create_window(app, spec);
    auto const windowC = create_window(app, spec);

    // Move the third window to the mark
    std::string const move_payload = "move container to mark meow";
    uint32_t move_payload_len = static_cast<uint32_t>(move_payload.size());
    ipc_single_command(socket_fd, IPC_COMMAND, move_payload.c_str(), &move_payload_len);

    // Assert that the third window is in the second position on its parent
    auto const container = compositor_state->focused_container();
    EXPECT_THAT(container->window(), Eq(windowC));
    EXPECT_THAT(container->get_parent().lock()->get_index_of_node(container), Eq(1));
    ipc_close_socket(socket_fd);
}

struct LayoutSingleWindowPolicyData
{
    std::string layout_command;
    LayoutScheme scheme;
};

class LayoutSingleWindowPolicyTest : public SingleWindowPolicyTest, public WithParamInterface<LayoutSingleWindowPolicyData>
{
};

TEST_P(LayoutSingleWindowPolicyTest, LayoutCommandTest)
{
    auto const param = GetParam();

    // Open up the connection
    auto const socket_path = get_socketpath();
    auto const socket_fd = ipc_open_socket(socket_path);

    // Open a first window and mark it
    auto const app = open_application("test");
    miral::WindowSpecification const spec;
    auto const windowA = create_window(app, spec);
    std::string const split_payload = param.layout_command;
    uint32_t len = static_cast<uint32_t>(split_payload.size());
    ipc_single_command(socket_fd, IPC_COMMAND, split_payload.c_str(), &len);

    auto const container = compositor_state->focused_container();
    EXPECT_THAT(container->get_parent().lock()->get_scheme(), Eq(param.scheme));
    ipc_close_socket(socket_fd);
}

INSTANTIATE_TEST_SUITE_P(
    LayoutSingleWindowPolicyTest,
    LayoutSingleWindowPolicyTest,
    ::testing::Values(
        LayoutSingleWindowPolicyData { { "layout splitv" }, LayoutScheme::vertical },
        LayoutSingleWindowPolicyData { { "layout splith" }, LayoutScheme::horizontal },
        LayoutSingleWindowPolicyData { { "layout tabbed" }, LayoutScheme::tabbing },
        LayoutSingleWindowPolicyData { { "layout stacking" }, LayoutScheme::stacking },
        LayoutSingleWindowPolicyData { { "layout default" }, LayoutScheme::horizontal },
        LayoutSingleWindowPolicyData { { "layout splith; layout toggle split" }, LayoutScheme::vertical },
        LayoutSingleWindowPolicyData { { "layout splith; layout toggle splith tabbed" }, LayoutScheme::tabbing }));

TEST_F(DoubleWindowPolicyTest, MoveWorkspaceToNextOutput)
{
    // Setup: Create a new window and sanity check that it is on workspace 2
    auto const app = open_application("test");
    miral::WindowSpecification const spec;
    auto const window = create_window(app, spec);
    auto const output_having_workspace_taken = compositor_state->focused_container()->get_output();
    EXPECT_THAT(compositor_state->focused_container()->get_workspace()->num(), Eq(2));

    // Act: Issue a command to move the workspace to the next output
    auto const socket_path = get_socketpath();
    auto const socket_fd = ipc_open_socket(socket_path);
    std::string const payload = "move workspace to output next";
    uint32_t payload_len = static_cast<uint32_t>(payload.size());
    ipc_single_command(socket_fd, IPC_COMMAND, payload.c_str(), &payload_len);

    // Expect: that the current output has workspace 2 and the other output has workspace 3.
    // The old output is given the first available workspace before workspace 2 is focused
    // on its new output, so workspace 1 still exists at that point. Workspace 1 is deleted
    // afterward because it is empty and no longer active.
    EXPECT_THAT(output_having_workspace_taken->get_workspaces()[0]->num(), Eq(3));
    EXPECT_THAT(compositor_state->focused_container()->get_output()->get_workspaces()[0]->num(), Eq(2));
    ipc_close_socket(socket_fd);
}

TEST_F(TripleHorizontalWindowPolicyTest, MoveWorkspaceToLeftOutput)
{
    // Setup: focus the last workspace before we begin
    auto const socket_path = get_socketpath();
    auto const socket_fd = ipc_open_socket(socket_path);
    std::string const focus_payload = "workspace --no-auto-back-and-forth 3";
    uint32_t focus_payload_len = static_cast<uint32_t>(focus_payload.size());
    ipc_single_command(socket_fd, IPC_COMMAND, focus_payload.c_str(), &focus_payload_len);

    // Setup: Create a new window and sanity check that it is on workspace 3
    auto const app = open_application("test");
    miral::WindowSpecification const spec;
    auto const window = create_window(app, spec);
    EXPECT_THAT(compositor_state->focused_container()->get_workspace()->num(), Eq(3));

    // Act: Issue a command to move the workspace to the left output
    std::string const payload = "move workspace to output left";
    uint32_t payload_len = static_cast<uint32_t>(payload.size());
    ipc_single_command(socket_fd, IPC_COMMAND, payload.c_str(), &payload_len);

    // Expect: that the container is still on workspace 3 but output 2
    EXPECT_THAT(compositor_state->focused_container()->get_output()->get_workspaces()[0]->num(), Eq(3));
    EXPECT_THAT(compositor_state->focused_container()->get_output()->get_area(), Eq(mir::geometry::Rectangle {
                                                                                     { 800,  0   },
                                                                                     { 1000, 600 }
    }));
    ipc_close_socket(socket_fd);
}

TEST_F(TripleHorizontalWindowPolicyTest, MoveWorkspaceToRightOutput)
{
    // Setup: focus the first workspace before we begin
    auto const socket_path = get_socketpath();
    auto const socket_fd = ipc_open_socket(socket_path);
    std::string const focus_payload = "workspace --no-auto-back-and-forth 1";
    uint32_t focus_payload_len = static_cast<uint32_t>(focus_payload.size());
    ipc_single_command(socket_fd, IPC_COMMAND, focus_payload.c_str(), &focus_payload_len);

    // Setup: Create a new window and sanity check that it is on workspace 1
    auto const app = open_application("test");
    miral::WindowSpecification const spec;
    auto const window = create_window(app, spec);
    EXPECT_THAT(compositor_state->focused_container()->get_workspace()->num(), Eq(1));

    // Act: Issue a command to move the workspace to the right output
    std::string const payload = "move workspace to output right";
    uint32_t payload_len = static_cast<uint32_t>(payload.size());
    ipc_single_command(socket_fd, IPC_COMMAND, payload.c_str(), &payload_len);

    // Expect: that the container is still on workspace 1 but output 2
    EXPECT_THAT(compositor_state->focused_container()->get_output()->get_workspaces()[0]->num(), Eq(1));
    EXPECT_THAT(compositor_state->focused_container()->get_output()->get_area(), Eq(mir::geometry::Rectangle {
                                                                                     { 800,  0   },
                                                                                     { 1000, 600 }
    }));
    ipc_close_socket(socket_fd);
}

class DoubleVerticalWindowPolicyTest : public DoubleWindowPolicyTest
{
public:
    DoubleVerticalWindowPolicyTest() :
        DoubleWindowPolicyTest()
    {
        server.wrap_display_configuration_policy([&](std::shared_ptr<mg::DisplayConfigurationPolicy> const&)
                                                     -> std::shared_ptr<mg::DisplayConfigurationPolicy>
        {
            return std::make_shared<test::VerticalDisplayConfigurationPolicy>();
        });
    }

protected:
    auto get_initial_output_configs() -> std::vector<mir::graphics::DisplayConfigurationOutput> override
    {
        return output_configs_from_output_rectangles({
            mir::geometry::Rectangle { { 0, 0 },   { 800, 600 } },
            mir::geometry::Rectangle { { 0, 600 }, { 800, 800 } }
        });
    }
};

TEST_F(DoubleVerticalWindowPolicyTest, MoveWorkspaceToUpOutput)
{
    // Setup: focus the first workspace before we begin
    auto const socket_path = get_socketpath();
    auto const socket_fd = ipc_open_socket(socket_path);
    std::string const focus_payload = "workspace --no-auto-back-and-forth 2";
    uint32_t focus_payload_len = static_cast<uint32_t>(focus_payload.size());
    ipc_single_command(socket_fd, IPC_COMMAND, focus_payload.c_str(), &focus_payload_len);

    // Setup: Create a new window and sanity check that it is on workspace 2
    auto const app = open_application("test");
    miral::WindowSpecification const spec;
    auto const window = create_window(app, spec);
    EXPECT_THAT(compositor_state->focused_container()->get_workspace()->num(), Eq(2));

    // Act: Issue a command to move the workspace to the up output
    std::string const payload = "move workspace to output up";
    uint32_t payload_len = static_cast<uint32_t>(payload.size());
    ipc_single_command(socket_fd, IPC_COMMAND, payload.c_str(), &payload_len);

    // Expect: that the container is still on workspace 2 but output 1
    EXPECT_THAT(compositor_state->focused_container()->get_output()->get_workspaces()[0]->num(), Eq(2));
    EXPECT_THAT(compositor_state->focused_container()->get_output()->get_area(), Eq(mir::geometry::Rectangle {
                                                                                     { 0,   0   },
                                                                                     { 800, 600 }
    }));
    ipc_close_socket(socket_fd);
}

TEST_F(DoubleVerticalWindowPolicyTest, MoveWorkspaceToDownOutput)
{
    // Setup: focus the first workspace before we begin
    auto const socket_path = get_socketpath();
    auto const socket_fd = ipc_open_socket(socket_path);
    std::string const focus_payload = "workspace --no-auto-back-and-forth 1";
    uint32_t focus_payload_len = static_cast<uint32_t>(focus_payload.size());
    ipc_single_command(socket_fd, IPC_COMMAND, focus_payload.c_str(), &focus_payload_len);

    // Setup: Create a new window and sanity check that it is on workspace 1
    auto const app = open_application("test");
    miral::WindowSpecification const spec;
    auto const window = create_window(app, spec);
    EXPECT_THAT(compositor_state->focused_container()->get_workspace()->num(), Eq(1));

    // Act: Issue a command to move the workspace to the up output
    std::string const payload = "move workspace to output down";
    uint32_t payload_len = static_cast<uint32_t>(payload.size());
    ipc_single_command(socket_fd, IPC_COMMAND, payload.c_str(), &payload_len);

    // Expect: that the container is still on workspace 1 but output 2
    EXPECT_THAT(compositor_state->focused_container()->get_output()->get_workspaces()[0]->num(), Eq(1));
    EXPECT_THAT(compositor_state->focused_container()->get_output()->get_area(), Eq(mir::geometry::Rectangle {
                                                                                     { 0,   600 },
                                                                                     { 800, 800 }
    }));
    ipc_close_socket(socket_fd);
}

// ---- FreestyleWindowContainer policy tests ----

/// Helper: returns the first container in focus_order that is a FreestyleWindowContainer.
static std::shared_ptr<FreestyleWindowContainer> first_freestyle(CompositorState const& state)
{
    for (auto const& weak : state.windows())
    {
        if (auto const container = weak.lock())
        {
            if (auto const freestyle = std::dynamic_pointer_cast<FreestyleWindowContainer>(container))
                return freestyle;
        }
    }
    return nullptr;
}

TEST_F(SingleWindowPolicyTest, DialogWindowCreatesFreestyleWindowContainer)
{
    auto const app = open_application("test");
    miral::WindowSpecification spec;
    spec.type() = mir_window_type_dialog;
    create_window(app, spec);

    EXPECT_THAT(first_freestyle(*compositor_state), Ne(nullptr));
}

TEST_F(SingleWindowPolicyTest, SatelliteWindowCreatesFreestyleWindowContainer)
{
    auto const app = open_application("test");
    miral::WindowSpecification spec;
    spec.type() = mir_window_type_satellite;
    create_window(app, spec);

    EXPECT_THAT(first_freestyle(*compositor_state), Ne(nullptr));
}

TEST_F(SingleWindowPolicyTest, UtilityWindowCreatesFreestyleWindowContainer)
{
    auto const app = open_application("test");
    miral::WindowSpecification spec;
    spec.type() = mir_window_type_utility;
    create_window(app, spec);

    EXPECT_THAT(first_freestyle(*compositor_state), Ne(nullptr));
}

TEST_F(SingleWindowPolicyTest, FullscreenByDefaultWindowCreatesFreestyleWindowContainer)
{
    auto const app = open_application("test");
    miral::WindowSpecification spec;
    spec.state() = mir_window_state_fullscreen;
    create_window(app, spec);

    EXPECT_THAT(first_freestyle(*compositor_state), Ne(nullptr));
    EXPECT_THAT(compositor_state->first_tiling(), Eq(nullptr));
}

TEST_F(SingleWindowPolicyTest, NormalWindowIsNotFreestyleWindowContainer)
{
    auto const app = open_application("test");
    miral::WindowSpecification spec;
    auto const window = create_window(app, spec);

    EXPECT_THAT(first_freestyle(*compositor_state), Eq(nullptr));
    EXPECT_THAT(compositor_state->first_tiling(), Ne(nullptr));
    EXPECT_THAT(compositor_state->first_tiling()->window(), Eq(window));
}

TEST_F(SingleWindowPolicyTest, FreestyleWindowIsNotTiling)
{
    auto const app = open_application("test");
    miral::WindowSpecification spec;
    spec.type() = mir_window_type_dialog;
    create_window(app, spec);

    EXPECT_THAT(compositor_state->first_tiling(), Eq(nullptr));
}

TEST_F(SingleWindowPolicyTest, FreestyleWindowIsNotAnchored)
{
    auto const app = open_application("test");
    miral::WindowSpecification spec;
    spec.type() = mir_window_type_dialog;
    create_window(app, spec);

    auto const container = first_freestyle(*compositor_state);
    ASSERT_THAT(container, Ne(nullptr));
    EXPECT_FALSE(container->anchored());
}

TEST_F(SingleWindowPolicyTest, DialogWindowInheritsWorkspaceFromParent)
{
    auto const app = open_application("test");

    // Create a normal tiling window first
    miral::WindowSpecification parent_spec;
    auto const parent_window = create_window(app, parent_spec);
    auto const parent_container = compositor_state->first_tiling();
    ASSERT_THAT(parent_container, Ne(nullptr));
    auto const parent_workspace = parent_container->get_workspace();
    ASSERT_THAT(parent_workspace, Ne(nullptr));

    // Create a dialog with the tiling window as its parent
    miral::WindowSpecification child_spec;
    child_spec.type() = mir_window_type_dialog;
    child_spec.parent() = parent_window;
    create_window(app, child_spec);

    auto const dialog = first_freestyle(*compositor_state);
    ASSERT_THAT(dialog, Ne(nullptr));
    EXPECT_EQ(dialog->get_workspace(), parent_workspace);
}

TEST_F(SingleWindowPolicyTest, FreestyleWindowWithoutParentOpensOnActiveWorkspace)
{
    auto const app = open_application("test");
    miral::WindowSpecification spec;
    spec.type() = mir_window_type_dialog;
    create_window(app, spec);

    auto const container = first_freestyle(*compositor_state);
    ASSERT_THAT(container, Ne(nullptr));
    EXPECT_THAT(container->get_workspace(), Ne(nullptr));
}

// ---- Floating workspace placement across outputs ----

namespace
{
/// Runs a single IPC command against the compositor under test.
void run_ipc_command(int socket_fd, std::string const& payload)
{
    auto payload_len = static_cast<uint32_t>(payload.size());
    ipc_single_command(socket_fd, IPC_COMMAND, payload.c_str(), &payload_len);
}

mir::geometry::Rectangle const right_output_area {
    { 800,  0   },
    { 1000, 600 }
};

void move_pointer_to(mir_test_framework::WindowManagementTestHarness const& harness, geom::PointF const& position)
{
    auto const move_event = mir::events::make_pointer_event(
        0,
        std::chrono::system_clock::now().time_since_epoch(),
        mir_input_event_modifier_none,
        mir_pointer_action_motion,
        MirPointerButtons { 0 },
        position,
        {},
        mir_pointer_axis_source_none,
        {},
        {});
    harness.publish_event(*move_event);
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
}

/// Reproduces the setup from https://github.com/miracle-wm-org/miracle-wm/issues/1001:
///   1. The pointer moves onto the left output and a tiled window is opened on workspace 1.
///   2. "focus output right" focuses the right output (and its empty workspace 2).
void focus_right_output_after_opening_window_on_left_output(
    mir_test_framework::WindowManagementTestHarness& harness,
    std::shared_ptr<CompositorState> const& compositor_state,
    miral::Application const& app,
    int socket_fd)
{
    move_pointer_to(harness, { 100, 100 });
    harness.create_window(app, miral::WindowSpecification {});
    ASSERT_THAT(compositor_state->first_tiling(), Ne(nullptr));
    ASSERT_THAT(compositor_state->first_tiling()->get_workspace()->num(), Eq(1));

    run_ipc_command(socket_fd, "focus output right");
}
}

TEST_F(DoubleWindowPolicyTest, FloatedWindowWithoutSizeIsPlacedOnItsWorkspaceOutput)
{
    auto const socket_fd = ipc_open_socket(get_socketpath());
    auto const app = open_application("test");
    run_ipc_command(socket_fd, "workspace 2 policy float");
    focus_right_output_after_opening_window_on_left_output(*this, compositor_state, app, socket_fd);

    // The client does not request a size, which is typical of an xdg toplevel's first commit.
    // Mir centres its default size on the active window's output without setting a size on the
    // spec, so the window is centred with that same default size on its workspace's output.
    auto const window = create_window(app, miral::WindowSpecification {});

    auto const container = first_freestyle(*compositor_state);
    ASSERT_THAT(container, Ne(nullptr));
    ASSERT_THAT(container->get_workspace()->num(), Eq(2));
    EXPECT_THAT(window.top_left(), Eq(mir::geometry::Point { 800 + (1000 - 640) / 2, (600 - 480) / 2 }));
    ipc_close_socket(socket_fd);
}

TEST_F(DoubleWindowPolicyTest, FloatedWindowWithSizeIsCentredOnItsWorkspaceOutput)
{
    auto const socket_fd = ipc_open_socket(get_socketpath());
    auto const app = open_application("test");
    run_ipc_command(socket_fd, "workspace 2 policy float");
    focus_right_output_after_opening_window_on_left_output(*this, compositor_state, app, socket_fd);

    miral::WindowSpecification spec;
    spec.size() = mir::geometry::Size { 400, 300 };
    auto const window = create_window(app, spec);

    auto const container = first_freestyle(*compositor_state);
    ASSERT_THAT(container, Ne(nullptr));
    ASSERT_THAT(container->get_workspace()->num(), Eq(2));
    EXPECT_THAT(window.top_left(), Eq(mir::geometry::Point { 800 + (1000 - 400) / 2, (600 - 300) / 2 }));
    ipc_close_socket(socket_fd);
}

TEST_F(DoubleWindowPolicyTest, ParentlessFreestyleWindowIsPlacedOnItsWorkspaceOutput)
{
    auto const socket_fd = ipc_open_socket(get_socketpath());
    auto const app = open_application("test");
    focus_right_output_after_opening_window_on_left_output(*this, compositor_state, app, socket_fd);

    // A utility window is freestyle even though the workspace tiles new windows.
    miral::WindowSpecification spec;
    spec.type() = mir_window_type_utility;
    spec.size() = mir::geometry::Size { 400, 300 };
    auto const window = create_window(app, spec);

    auto const container = first_freestyle(*compositor_state);
    ASSERT_THAT(container, Ne(nullptr));
    ASSERT_THAT(container->get_workspace()->num(), Eq(2));
    EXPECT_THAT(window.top_left(), Eq(mir::geometry::Point { 800 + (1000 - 400) / 2, (600 - 300) / 2 }));
    ipc_close_socket(socket_fd);
}

TEST_F(DoubleWindowPolicyTest, FullscreenByDefaultWindowFillsItsWorkspaceOutput)
{
    auto const socket_fd = ipc_open_socket(get_socketpath());
    auto const app = open_application("test");
    focus_right_output_after_opening_window_on_left_output(*this, compositor_state, app, socket_fd);

    miral::WindowSpecification spec;
    spec.state() = mir_window_state_fullscreen;
    auto const window = create_window(app, spec);

    auto const container = first_freestyle(*compositor_state);
    ASSERT_THAT(container, Ne(nullptr));
    ASSERT_THAT(container->get_workspace()->num(), Eq(2));
    EXPECT_THAT(window.top_left(), Eq(right_output_area.top_left));
    EXPECT_THAT(window.size(), Eq(right_output_area.size));
    ipc_close_socket(socket_fd);
}

// ---- Focusing a container by criteria ----

/// https://github.com/miracle-wm-org/miracle-wm/issues/987
TEST_F(DoubleWindowPolicyTest, FocusByConIdSwitchesToTheWorkspaceOfTheContainer)
{
    auto const socket_fd = ipc_open_socket(get_socketpath());
    auto const app = open_application("test");

    // Arrange: one window on the current workspace and another on a second
    // workspace of the same output, then return to the first workspace.
    create_window(app, miral::WindowSpecification {});
    auto const first = compositor_state->focused_container();
    ASSERT_THAT(first, Ne(nullptr));
    auto const first_workspace = first->get_workspace();
    ASSERT_THAT(first_workspace, Ne(nullptr));

    run_ipc_command(socket_fd, "workspace 9");
    create_window(app, miral::WindowSpecification {});
    auto const target = compositor_state->focused_container();
    ASSERT_THAT(target, Ne(nullptr));
    ASSERT_THAT(target, Ne(first));
    auto const target_workspace = target->get_workspace();
    ASSERT_THAT(target_workspace, Ne(nullptr));
    ASSERT_THAT(target_workspace->num(), Eq(9));
    ASSERT_THAT(target_workspace->get_output(), Eq(first_workspace->get_output()));

    run_ipc_command(socket_fd, "workspace " + std::to_string(first_workspace->num().value()));
    ASSERT_THAT(compositor_state->focused_container(), Eq(first));
    ASSERT_THAT(target_workspace->get_output()->active(), Eq(first_workspace));

    // Act
    auto const con_id = reinterpret_cast<std::uintptr_t>(target.get());
    run_ipc_command(socket_fd, "[con_id=" + std::to_string(con_id) + "] focus");

    // Expect: the target's workspace is shown and the target is focused.
    EXPECT_THAT(target_workspace->get_output()->active(), Eq(target_workspace));
    EXPECT_THAT(compositor_state->focused_container(), Eq(target));
    ipc_close_socket(socket_fd);
}

// ---- Binding event tests ----

namespace
{

class KeyBindingTestConfig : public test::StubConfiguration
{
public:
    std::function<bool(MirKeyboardAction, uint32_t, unsigned int, std::function<bool(DefaultKeyCommand)> const&)>
        on_matches_key_command;

    bool matches_key_command(
        MirKeyboardAction action,
        uint32_t keysym,
        unsigned int modifiers,
        std::function<bool(DefaultKeyCommand)> const& f) const override
    {
        if (on_matches_key_command)
            return on_matches_key_command(action, keysym, modifiers, f);
        return false;
    }
};

} // namespace

class BindingEventPolicyTest : public PolicyTest
{
public:
    BindingEventPolicyTest() :
        config { std::make_shared<KeyBindingTestConfig>() },
        mock_listener { std::make_shared<NiceMock<test::MockBindingEventListener>>() }
    {
    }

    auto get_builder() -> mir_test_framework::WindowManagementPolicyBuilder override
    {
        return [&](miral::WindowManagerTools const& tools)
        {
            auto policy = std::make_unique<Policy>(
                tools,
                server,
                launcher,
                config,
                compositor_state,
                std::make_shared<OutputListenerMultiplexer>(),
                std::make_shared<DisplayConfig>(),
                std::make_shared<ConfigObserverRegistrar>(),
                miral::Magnifier(),
                std::make_shared<SamplerRegistry>(config),
                std::make_shared<SessionLockObserverRegistrar>(),
                std::make_shared<ShutdownRequest>());
            policy_ptr = policy.get();
            return policy;
        };
    }

    auto get_initial_output_configs() -> std::vector<mir::graphics::DisplayConfigurationOutput> override
    {
        return output_configs_from_output_rectangles({
            mir::geometry::Rectangle { { 0, 0 }, { 800, 600 } }
        });
    }

    void SetUp() override
    {
        PolicyTest::SetUp();
        policy_ptr->override_binding_event_listener(mock_listener.get());
    }

    std::shared_ptr<KeyBindingTestConfig> config;
    std::shared_ptr<NiceMock<test::MockBindingEventListener>> mock_listener;
    Policy* policy_ptr = nullptr;
};

TEST_F(BindingEventPolicyTest, BindingEventNotSentWhenKeybindHandlerReturnsFalse)
{
    // ResizeUp returns false in normal (non-resize) mode, so no binding event should fire.
    config->on_matches_key_command = [](MirKeyboardAction action, uint32_t keysym, unsigned int,
                                         std::function<bool(DefaultKeyCommand)> const& f) -> bool
    {
        if (action == mir_keyboard_action_down && keysym == XKB_KEY_Up)
            return f(DefaultKeyCommand::ResizeUp);
        return false;
    };

    EXPECT_CALL(*mock_listener, on_binding_event).Times(0);

    auto const event = mir::events::make_key_event(
        mir_input_event_type_key,
        std::chrono::system_clock::now().time_since_epoch(),
        mir_keyboard_action_down,
        XKB_KEY_Up,
        KEY_UP,
        mir_input_event_modifier_meta);
    publish_event(*event);
}

TEST_F(BindingEventPolicyTest, BindingEventSentWhenKeybindHandlerReturnsTrue)
{
    // SelectWorkspace1 always returns true, so the binding event must fire exactly once.
    config->on_matches_key_command = [](MirKeyboardAction action, uint32_t keysym, unsigned int,
                                         std::function<bool(DefaultKeyCommand)> const& f) -> bool
    {
        if (action == mir_keyboard_action_down && keysym == XKB_KEY_1)
            return f(DefaultKeyCommand::SelectWorkspace1);
        return false;
    };

    EXPECT_CALL(*mock_listener, on_binding_event).Times(1);

    auto const event = mir::events::make_key_event(
        mir_input_event_type_key,
        std::chrono::system_clock::now().time_since_epoch(),
        mir_keyboard_action_down,
        XKB_KEY_1,
        KEY_1,
        mir_input_event_modifier_meta);
    publish_event(*event);
}

// ---- Workspace switch animation ----

/// A single output with animations enabled. The workspace switch is a long
/// slide and fade so that a test can reliably observe it while it runs, and
/// every other animation is disabled so that it completes instantly.
class AnimatedSingleOutputPolicyTest : public PolicyTest
{
public:
    AnimatedSingleOutputPolicyTest() :
        config { std::make_shared<test::StubConfiguration>() }
    {
        config->animations_enabled = true;

        AnimationDefinition instant;
        instant.data = { BuiltInAnimationDefinition { .type = BultInAnimationType::disabled } };
        config->set_animation_definition(AnimateableEvent::window_open, instant);
        config->set_animation_definition(AnimateableEvent::window_move, instant);
        config->set_animation_definition(AnimateableEvent::window_close, instant);

        AnimationDefinition workspace_switch;
        workspace_switch.duration_seconds = 5.f;
        workspace_switch.data = {
            BuiltInAnimationDefinition { .type = BultInAnimationType::slide },
            BuiltInAnimationDefinition { .type = BultInAnimationType::fade }
        };
        config->set_animation_definition(AnimateableEvent::workspace_switch, workspace_switch);
    }

    auto get_builder() -> mir_test_framework::WindowManagementPolicyBuilder override
    {
        return [&](miral::WindowManagerTools const& tools)
        {
            return std::make_unique<Policy>(
                tools,
                server,
                launcher,
                config,
                compositor_state,
                std::make_shared<OutputListenerMultiplexer>(),
                std::make_shared<DisplayConfig>(),
                std::make_shared<ConfigObserverRegistrar>(),
                miral::Magnifier(),
                std::make_shared<SamplerRegistry>(config),
                std::make_shared<SessionLockObserverRegistrar>(),
                std::make_shared<ShutdownRequest>());
        };
    }

    auto get_initial_output_configs() -> std::vector<mir::graphics::DisplayConfigurationOutput> override
    {
        return output_configs_from_output_rectangles({
            mir::geometry::Rectangle { { 0, 0 }, { 800, 600 } }
        });
    }

    std::shared_ptr<test::StubConfiguration> config;
};

TEST_F(AnimatedSingleOutputPolicyTest, MovedWindowIsNotPartOfTheWorkspaceSwitchAnimation)
{
    auto const socket_fd = ipc_open_socket(get_socketpath());
    auto const app = open_application("test");
    create_window(app, miral::WindowSpecification {});
    auto const container = std::dynamic_pointer_cast<WindowContainer>(compositor_state->focused_container());
    ASSERT_THAT(container, Ne(nullptr));
    ASSERT_THAT(container->get_workspace()->num(), Eq(1));

    // Act: move the window to a new workspace, which switches to that workspace.
    run_ipc_command(socket_fd, "move container to workspace 2");
    auto const workspace = container->get_workspace();
    ASSERT_THAT(workspace->num(), Eq(2));

    // Wait for the switch animation to be visibly underway. The animator runs
    // on its own thread, so the first frame may not have landed yet.
    auto const deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
    while (workspace->transform() == glm::mat4(1.f) && std::chrono::steady_clock::now() < deadline)
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    ASSERT_THAT(workspace->transform(), Ne(glm::mat4(1.f)));

    // Expect: the workspace is sliding in, but the window that was moved onto
    // it stays exactly where it was, fully opaque and focused.
    EXPECT_THAT(container->get_workspace_transform(), Eq(glm::mat4(1.f)));
    EXPECT_THAT(container->get_alpha(), Eq(1.f));
    EXPECT_THAT(compositor_state->focused_container(), Eq(container));
    ipc_close_socket(socket_fd);
}
