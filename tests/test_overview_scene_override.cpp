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

#include "overview_scene_override.h"
#include "stub_output_reassignment_scheduler.h"

#include "animator.h"
#include "compositor_state.h"
#include "grid_layout.h"
#include "leaf_container.h"
#include "mock_command_controller.h"
#include "mock_output.h"
#include "mock_output_factory.h"
#include "mock_parent_container.h"
#include "mock_session.h"
#include "mock_surface.h"
#include "mock_window_controller.h"
#include "mock_workspace.h"
#include "output_manager.h"
#include "overview_controller.h"
#include "overview_scene_override_delegate.h"
#include "scene_override.h"
#include "shell_application_spawner.h"
#include "shell_component_container.h"
#include "stub_configuration.h"
#include "workspace_manager.h"
#include "workspace_observer.h"

#include <gmock/gmock.h>
#include <gtest/gtest.h>
#include <linux/input-event-codes.h>
#include <mir/events/event_builders.h>
#include <mir/scene/surface.h>
#include <miral/window_specification.h>
#include <unordered_map>
#include <xkbcommon/xkbcommon-keysyms.h>

using namespace miracle;
using namespace testing;
namespace geom = mir::geometry;

namespace
{
geom::Rectangle const OUTPUT_AREA {
    { 0,    0    },
    { 1920, 1080 }
};

geom::Size const TOPLEVEL_SIZE { 400, 300 };

/// Records what the overview asked the desktop to do.
class RecordingDelegate : public OverviewSceneOverrideDelegate
{
public:
    void on_exit_started() override { exit_started = true; }
    void on_workspace_selected(uint32_t id) override { selected_workspace = id; }
    void on_output_selected(int id) override { selected_output = id; }
    void on_done() override { done = true; }

    bool exit_started = false;
    bool done = false;
    std::optional<uint32_t> selected_workspace;
    std::optional<int> selected_output;
};

/// The shell component container needs one, but the overview never drives it.
class NoopShellDelegate : public ShellApplicationDelegate
{
public:
    void place_window(miral::WindowSpecification&) override { }
    void handle_ready(std::shared_ptr<Container> const&) override { }
};
}

/// One output carrying two workspaces, with whatever windows a test chooses to
/// put into the focus order.
class OverviewSceneOverrideTest : public Test
{
public:
    OverviewSceneOverrideTest() :
        session { std::make_shared<NiceMock<test::MockSession>>() },
        app { session }
    {
        workspaces.push_back(first_workspace);
        workspaces.push_back(second_workspace);

        for (auto const& workspace : { first_workspace, second_workspace })
        {
            ON_CALL(*workspace, get_output()).WillByDefault(Invoke([weak = std::weak_ptr(output)]
            {
                return std::static_pointer_cast<AbstractOutput>(weak.lock());
            }));
        }
        ON_CALL(*first_workspace, id()).WillByDefault(Return(1));
        ON_CALL(*second_workspace, id()).WillByDefault(Return(2));

        ON_CALL(*output, id()).WillByDefault(Return(1));
        ON_CALL(*output, is_defunct()).WillByDefault(Return(false));
        ON_CALL(*output, get_area()).WillByDefault(ReturnRef(OUTPUT_AREA));
        ON_CALL(*output, get_app_zones()).WillByDefault(ReturnRef(app_zones));
        ON_CALL(*output, get_workspaces()).WillByDefault(Invoke([this]
        {
            return workspaces;
        }));
        ON_CALL(*output, active()).WillByDefault(Invoke([weak = std::weak_ptr(first_workspace)]
        {
            return std::static_pointer_cast<AbstractWorkspace>(weak.lock());
        }));

        auto factory = std::make_unique<NiceMock<test::MockOutputFactory>>();
        ON_CALL(*factory, create(_, _, _))
            .WillByDefault(Return(std::static_pointer_cast<AbstractOutput>(output)));

        output_manager = std::make_shared<OutputManager>(std::move(factory), std::make_unique<test::StubOutputReassignmentScheduler>());
        workspace_manager = std::make_shared<WorkspaceManager>(
            std::make_shared<WorkspaceObserverRegistrar>(), config, output_manager);
        output_manager->create("Output1", 1, OUTPUT_AREA, *workspace_manager);
        output_manager->focus(1);

        // The occlusion bypass reaches a window's container through the
        // controller, so without this it silently flags nothing.
        ON_CALL(*window_controller, get_window_container(_))
            .WillByDefault(Invoke([this](miral::Window const& window)
        {
            auto const it = containers_by_surface.find(
                window.operator std::shared_ptr<mir::scene::Surface>().get());
            return it == containers_by_surface.end() ? nullptr : it->second;
        }));

        // The real one is synchronous, and the outro does its cleanup inside it.
        ON_CALL(*window_controller, invoke_under_lock(_))
            .WillByDefault(Invoke([](std::function<void()> const& f)
        {
            f();
        }));
    }

    std::unique_ptr<OverviewSceneOverride> create()
    {
        return OverviewSceneOverride::create(
            *output_manager, animator, window_controller, compositor_state, config, delegate);
    }

    /// A window that the overview treats as an ordinary toplevel: a tiled leaf,
    /// which is anchored and so never consults its [miral::WindowInfo].
    miral::Window add_toplevel()
    {
        auto const window = make_window();
        ON_CALL(*surfaces.back(), window_size()).WillByDefault(Return(TOPLEVEL_SIZE));
        auto leaf = std::make_shared<LeafContainer>(
            first_workspace,
            window_controller,
            geom::Rectangle {
                { 0,   0   },
                { 400, 300 }
        },
            config,
            parent,
            compositor_state);
        leaf->associate_to_window(window);
        compositor_state->add(leaf);
        remember(window, leaf);
        return window;
    }

    /// Makes every window look like a wallpaper to the classification helpers:
    /// below the application layer and attached to all four edges.
    void report_windows_as_backgrounds()
    {
        miral::WindowSpecification spec;
        spec.depth_layer() = mir_depth_layer_background;
        spec.attached_edges() = static_cast<MirPlacementGravity>(
            mir_placement_gravity_north | mir_placement_gravity_south
            | mir_placement_gravity_east | mir_placement_gravity_west);
        background_info = std::make_unique<miral::WindowInfo>(make_window(), spec);

        ON_CALL(*window_controller, info_for(An<miral::Window const&>()))
            .WillByDefault(ReturnRef(*background_info));
    }

    /// A wallpaper: a shell component attached to every edge, below the
    /// application layer.
    miral::Window add_background()
    {
        auto const window = make_window();
        auto container = std::make_shared<ShellComponentContainer>(
            window,
            window_controller,
            std::make_shared<NoopShellDelegate>(),
            output_manager,
            compositor_state);
        compositor_state->add(container);
        remember(window, container);
        return window;
    }

    /// The container the overview is expected to have flagged for \p window.
    std::shared_ptr<WindowContainer> container_of(miral::Window const& window)
    {
        return containers_by_surface.at(
            window.operator std::shared_ptr<mir::scene::Surface>().get());
    }

    /// The toplevels in the order the overview lays them out.
    std::vector<miral::Window> grid_order()
    {
        std::vector<miral::Window> result;
        for (auto const& weak : compositor_state->windows())
        {
            auto const container = weak.lock();
            if (std::dynamic_pointer_cast<LeafContainer>(container))
                result.push_back(container->window().value());
        }
        return result;
    }

    /// The middle of the grid slot at \p index, out of \p count toplevels.
    geom::PointF slot_center(size_t index, size_t count)
    {
        std::vector<geom::Rectangle> const reals(count, geom::Rectangle { {}, TOPLEVEL_SIZE });
        auto const slot = grid_layout::compute(OUTPUT_AREA, reals, grid_layout::Options {}).at(index);
        return { slot.x + slot.width / 2.f, slot.y + slot.height / 2.f };
    }

    /// The scale that the overview currently draws \p window at.
    float drawn_scale(OverviewSceneOverride& override_, miral::Window const& window)
    {
        std::vector<SceneOverridePlacement> out;
        auto const surface = window.operator std::shared_ptr<mir::scene::Surface>();
        override_.place(*surface, geom::Rectangle { {}, TOPLEVEL_SIZE }, out);
        return out.at(0).transformation[0][0];
    }

    void send_pointer(OverviewSceneOverride& override_, MirPointerAction action, geom::PointF const& position)
    {
        auto const event = mir::events::make_pointer_event(
            0,
            std::chrono::nanoseconds { 0 },
            mir_input_event_modifier_none,
            action,
            action == mir_pointer_action_button_down ? MirPointerButtons { mir_pointer_button_primary } : MirPointerButtons { 0 },
            position,
            {},
            mir_pointer_axis_source_none,
            {},
            {});
        override_.handle_pointer_event(
            mir_input_event_get_pointer_event(mir_event_get_input_event(event.get())));
    }

    void press(OverviewSceneOverride& override_, xkb_keysym_t keysym)
    {
        auto const event = mir::events::make_key_event(
            mir_input_event_type_key,
            std::chrono::nanoseconds { 0 },
            mir_keyboard_action_down,
            keysym,
            0,
            mir_input_event_modifier_none);
        override_.handle_keyboard_event(
            mir_input_event_get_keyboard_event(mir_event_get_input_event(event.get())));
    }

    void finish_animations()
    {
        animator->tick(10.f);
        animator->tick(10.f);
    }

protected:
    void remember(miral::Window const& window, std::shared_ptr<WindowContainer> const& container)
    {
        containers.push_back(container);
        containers_by_surface.emplace(
            window.operator std::shared_ptr<mir::scene::Surface>().get(), container);
    }

    miral::Window make_window()
    {
        auto const surface = std::make_shared<NiceMock<test::MockSurface>>();
        surfaces.push_back(surface);
        return miral::Window { app, surface };
    }

    std::shared_ptr<Config> config = std::make_shared<test::StubConfiguration>();
    std::shared_ptr<test::MockWindowController> window_controller
        = std::make_shared<NiceMock<test::MockWindowController>>();
    std::shared_ptr<CompositorState> compositor_state = std::make_shared<CompositorState>();
    std::shared_ptr<Animator> animator = std::make_shared<Animator>();
    RecordingDelegate delegate;

    std::shared_ptr<test::MockOutput> output = std::make_shared<NiceMock<test::MockOutput>>();
    std::shared_ptr<test::MockWorkspace> first_workspace
        = std::make_shared<NiceMock<test::MockWorkspace>>();
    std::shared_ptr<test::MockWorkspace> second_workspace
        = std::make_shared<NiceMock<test::MockWorkspace>>();
    std::vector<std::shared_ptr<AbstractWorkspace>> workspaces;
    std::vector<miral::Zone> app_zones;
    std::shared_ptr<OutputManager> output_manager;
    std::shared_ptr<WorkspaceManager> workspace_manager;
    std::shared_ptr<test::MockParentContainer> parent
        = std::make_shared<NiceMock<test::MockParentContainer>>();
    std::shared_ptr<test::MockSession> session;
    miral::Application app;
    std::vector<std::shared_ptr<test::MockSurface>> surfaces;
    /// The compositor state holds its windows weakly, so someone has to own them.
    std::vector<std::shared_ptr<WindowContainer>> containers;
    std::unordered_map<mir::scene::Surface const*, std::shared_ptr<WindowContainer>> containers_by_surface;
    std::unique_ptr<miral::WindowInfo> background_info;
};

TEST_F(OverviewSceneOverrideTest, RefusesToOpenOnAnEntirelyEmptyScene)
{
    // No windows and no furniture: there would be nothing to draw at any level.
    EXPECT_EQ(nullptr, create());
}

TEST_F(OverviewSceneOverrideTest, OpensWithNoWindowsWhenThereIsFurnitureToDraw)
{
    report_windows_as_backgrounds();

    add_background();

    // The workspace strip is the whole point of opening the overview on a
    // desktop with nothing running.
    EXPECT_NE(nullptr, create());
}

TEST_F(OverviewSceneOverrideTest, ClosingTheLastWindowKeepsTheOverviewUp)
{
    report_windows_as_backgrounds();

    add_background();
    auto const toplevel = add_toplevel();

    auto const override_ = create();
    ASSERT_NE(nullptr, override_);

    override_->handle_window_closed(toplevel);

    // An empty window strip is a perfectly good overview - the workspace strip
    // is still there to be reached.
    EXPECT_FALSE(delegate.done);
    EXPECT_FALSE(delegate.exit_started);
}

TEST_F(OverviewSceneOverrideTest, ClosingTheLastSurfaceOfAnyKindTearsTheOverviewDown)
{
    report_windows_as_backgrounds();

    auto const background = add_background();

    auto const override_ = create();
    ASSERT_NE(nullptr, override_);

    override_->handle_window_closed(background);

    // Nothing left to draw at any level, so the overview goes away.
    EXPECT_TRUE(delegate.done);
    EXPECT_TRUE(delegate.exit_started);
}

// ---- occlusion bypass ----

namespace
{
/// An Escape key press, which backs out of the window strip and exits.
mir::EventUPtr escape_press()
{
    return mir::events::make_key_event(
        mir_input_event_type_key,
        std::chrono::nanoseconds { 0 },
        mir_keyboard_action_down,
        XKB_KEY_Escape,
        KEY_ESC,
        mir_input_event_modifier_none);
}
}

TEST_F(OverviewSceneOverrideTest, OpeningKeepsEverythingItDrawsOutOfTheOcclusionCull)
{
    report_windows_as_backgrounds();

    auto const background = add_background();
    auto const toplevel = add_toplevel();

    auto const override_ = create();
    ASSERT_NE(nullptr, override_);

    // A window buried behind a maximised one, and the wallpaper behind
    // everything, are both fully covered where they really are, so Mir would
    // otherwise never hand them to the renderer.
    EXPECT_TRUE(container_of(toplevel)->occlusion_bypass());
    EXPECT_TRUE(container_of(background)->occlusion_bypass());
}

TEST_F(OverviewSceneOverrideTest, CancellingPutsEverythingBackIntoTheOcclusionCull)
{
    report_windows_as_backgrounds();

    auto const background = add_background();
    auto const toplevel = add_toplevel();

    auto const override_ = create();
    ASSERT_NE(nullptr, override_);
    ASSERT_TRUE(container_of(toplevel)->occlusion_bypass());
    ASSERT_TRUE(container_of(background)->occlusion_bypass());

    override_->handle_output_changed();

    EXPECT_FALSE(container_of(toplevel)->occlusion_bypass());
    EXPECT_FALSE(container_of(background)->occlusion_bypass());
}

TEST_F(OverviewSceneOverrideTest, CancelTearsTheOverviewDownAtOnce)
{
    report_windows_as_backgrounds();

    add_background();
    auto const toplevel = add_toplevel();

    auto const override_ = create();
    ASSERT_NE(nullptr, override_);

    override_->cancel();

    EXPECT_TRUE(delegate.exit_started);
    EXPECT_TRUE(delegate.done);
    EXPECT_FALSE(container_of(toplevel)->occlusion_bypass());
}

TEST_F(OverviewSceneOverrideTest, CancellingDuringTheOutroEndsItWithoutWaiting)
{
    report_windows_as_backgrounds();

    add_background();
    auto const toplevel = add_toplevel();

    auto const override_ = create();
    ASSERT_NE(nullptr, override_);

    override_->handle_keyboard_event(mir_input_event_get_keyboard_event(
        mir_event_get_input_event(escape_press().get())));
    ASSERT_TRUE(delegate.exit_started);
    ASSERT_FALSE(delegate.done);

    // e.g. the session locking while the overview animates away
    override_->cancel();

    EXPECT_TRUE(delegate.done);
    EXPECT_FALSE(container_of(toplevel)->occlusion_bypass());
}

namespace
{
/// Makes Super the primary modifier, so that tapping it enters the overview.
class SuperPrimaryConfiguration : public test::StubConfiguration
{
public:
    [[nodiscard]] MirInputEventModifier get_input_event_modifier() const override { return mir_input_event_modifier_meta; }
};

void tap_super(OverviewController& controller)
{
    for (auto const action : { mir_keyboard_action_down, mir_keyboard_action_up })
    {
        auto const event = mir::events::make_key_event(
            mir_input_event_type_key,
            std::chrono::nanoseconds { 0 },
            action,
            XKB_KEY_Super_L,
            KEY_LEFTMETA,
            mir_input_event_modifier_meta);
        controller.handle_keyboard_event(
            mir_input_event_get_keyboard_event(mir_event_get_input_event(event.get())),
            mir_input_event_modifier_meta);
    }
}
}

TEST_F(OverviewSceneOverrideTest, TappingSuperOpensTheOverview)
{
    report_windows_as_backgrounds();
    add_background();
    add_toplevel();

    auto const command_controller = std::make_shared<NiceMock<test::MockCommandController>>();
    OverviewController controller(
        compositor_state, output_manager, animator, window_controller,
        std::make_shared<SuperPrimaryConfiguration>(), command_controller);

    EXPECT_CALL(*command_controller, set_mode(WindowManagerMode::overview));
    tap_super(controller);

    auto const installed = compositor_state->scene_override_manager()->try_resolve();
    ASSERT_NE(nullptr, installed);

    // Cancelling must hand the scene back, as it does when the session locks.
    EXPECT_CALL(*command_controller, set_mode(WindowManagerMode::normal));
    installed->cancel();
    EXPECT_EQ(nullptr, compositor_state->scene_override_manager()->try_resolve());
}

TEST_F(OverviewSceneOverrideTest, TappingSuperDoesNotOpenTheOverviewWhileLocked)
{
    report_windows_as_backgrounds();
    add_background();
    add_toplevel();
    compositor_state->mode(WindowManagerMode::locked);

    auto const command_controller = std::make_shared<NiceMock<test::MockCommandController>>();
    OverviewController controller(
        compositor_state, output_manager, animator, window_controller,
        std::make_shared<SuperPrimaryConfiguration>(), command_controller);

    EXPECT_CALL(*command_controller, set_mode(_)).Times(0);
    tap_super(controller);
    EXPECT_EQ(nullptr, compositor_state->scene_override_manager()->try_resolve());
}

TEST_F(OverviewSceneOverrideTest, DestroyingAnOverrideThatWasNeverInstalledRestoresTheCull)
{
    report_windows_as_backgrounds();

    auto const background = add_background();
    auto const toplevel = add_toplevel();

    // The scene override manager takes the override by value and destroys it
    // where something else already holds the scene, so no exit path ever runs.
    auto override_ = create();
    ASSERT_NE(nullptr, override_);
    ASSERT_TRUE(container_of(toplevel)->occlusion_bypass());

    override_.reset();

    EXPECT_FALSE(container_of(toplevel)->occlusion_bypass());
    EXPECT_FALSE(container_of(background)->occlusion_bypass());
}

TEST_F(OverviewSceneOverrideTest, AWindowThatAppearsWhileTheOverviewIsUpIsBypassedToo)
{
    report_windows_as_backgrounds();

    add_background();
    add_toplevel();

    auto const override_ = create();
    ASSERT_NE(nullptr, override_);

    auto const joined = add_toplevel();
    override_->handle_window_added(joined);

    EXPECT_TRUE(container_of(joined)->occlusion_bypass());
}

TEST_F(OverviewSceneOverrideTest, ExitingPutsEverythingBackIntoTheOcclusionCull)
{
    report_windows_as_backgrounds();

    auto const background = add_background();
    auto const toplevel = add_toplevel();

    auto const override_ = create();
    ASSERT_NE(nullptr, override_);

    ASSERT_TRUE(container_of(toplevel)->occlusion_bypass());
    ASSERT_TRUE(container_of(background)->occlusion_bypass());

    override_->handle_keyboard_event(mir_input_event_get_keyboard_event(
        mir_event_get_input_event(escape_press().get())));

    // The outro clears the bypass at the very end of the exit animation.
    animator->tick(10.f);
    animator->tick(10.f);

    EXPECT_FALSE(container_of(toplevel)->occlusion_bypass());
    EXPECT_FALSE(container_of(background)->occlusion_bypass());
}

// ---- window grid ----

namespace
{
float const REST_SCALE = 1.f / grid_layout::Options {}.hover_scale;
geom::PointF const EMPTY_SPACE { 5.f, 5.f };
}

TEST_F(OverviewSceneOverrideTest, HoveringAWindowScalesItUpAndLeavingScalesItBackDown)
{
    add_toplevel();
    add_toplevel();
    add_toplevel();
    auto const order = grid_order();

    auto const override_ = create();
    ASSERT_NE(nullptr, override_);

    send_pointer(*override_, mir_pointer_action_motion, slot_center(1, 3));
    finish_animations();
    EXPECT_NEAR(REST_SCALE, drawn_scale(*override_, order[0]), 0.001f);
    EXPECT_NEAR(1.f, drawn_scale(*override_, order[1]), 0.001f);
    EXPECT_NEAR(REST_SCALE, drawn_scale(*override_, order[2]), 0.001f);

    send_pointer(*override_, mir_pointer_action_motion, EMPTY_SPACE);
    finish_animations();
    EXPECT_NEAR(REST_SCALE, drawn_scale(*override_, order[1]), 0.001f);
}

TEST_F(OverviewSceneOverrideTest, ClickingAWindowFocusesItAndExits)
{
    add_toplevel();
    add_toplevel();
    add_toplevel();
    auto const order = grid_order();

    auto const override_ = create();
    ASSERT_NE(nullptr, override_);

    EXPECT_CALL(*window_controller, select_active_window(order[2]));
    send_pointer(*override_, mir_pointer_action_button_down, slot_center(2, 3));

    EXPECT_TRUE(delegate.exit_started);
    EXPECT_EQ(1, delegate.selected_output);
}

TEST_F(OverviewSceneOverrideTest, ClickingEmptySpaceExitsWithoutChangingTheFocus)
{
    add_toplevel();
    add_toplevel();

    auto const override_ = create();
    ASSERT_NE(nullptr, override_);

    EXPECT_CALL(*window_controller, select_active_window(_)).Times(0);
    send_pointer(*override_, mir_pointer_action_button_down, EMPTY_SPACE);

    EXPECT_TRUE(delegate.exit_started);
}

TEST_F(OverviewSceneOverrideTest, EscapeExitsWithoutFocusingTheHoveredWindow)
{
    add_toplevel();
    add_toplevel();

    auto const override_ = create();
    ASSERT_NE(nullptr, override_);

    send_pointer(*override_, mir_pointer_action_motion, slot_center(1, 2));

    EXPECT_CALL(*window_controller, select_active_window(_)).Times(0);
    press(*override_, XKB_KEY_Escape);

    EXPECT_TRUE(delegate.exit_started);
}

TEST_F(OverviewSceneOverrideTest, RightWalksTheHighlightAlongAndEnterTakesIt)
{
    add_toplevel();
    add_toplevel();
    add_toplevel();
    auto const order = grid_order();

    auto const override_ = create();
    ASSERT_NE(nullptr, override_);

    press(*override_, XKB_KEY_Right);
    press(*override_, XKB_KEY_Right);
    finish_animations();
    EXPECT_NEAR(1.f, drawn_scale(*override_, order[1]), 0.001f);

    EXPECT_CALL(*window_controller, select_active_window(order[1]));
    press(*override_, XKB_KEY_Return);
    EXPECT_TRUE(delegate.exit_started);
}

TEST_F(OverviewSceneOverrideTest, TheHighlightWrapsAroundBothEnds)
{
    add_toplevel();
    add_toplevel();
    add_toplevel();
    auto const order = grid_order();

    auto const override_ = create();
    ASSERT_NE(nullptr, override_);

    // Left with nothing highlighted starts from the far end.
    press(*override_, XKB_KEY_Left);
    finish_animations();
    EXPECT_NEAR(1.f, drawn_scale(*override_, order[2]), 0.001f);

    press(*override_, XKB_KEY_Right);
    finish_animations();
    EXPECT_NEAR(1.f, drawn_scale(*override_, order[0]), 0.001f);
    EXPECT_NEAR(REST_SCALE, drawn_scale(*override_, order[2]), 0.001f);
}

TEST_F(OverviewSceneOverrideTest, AnArrowKeyTakesTheHighlightFromAPointerThatHasNotMoved)
{
    add_toplevel();
    add_toplevel();
    add_toplevel();
    auto const order = grid_order();

    auto const override_ = create();
    ASSERT_NE(nullptr, override_);

    send_pointer(*override_, mir_pointer_action_motion, slot_center(0, 3));
    press(*override_, XKB_KEY_Right);

    // Same position again: not a real move, so the keyboard keeps the highlight.
    send_pointer(*override_, mir_pointer_action_motion, slot_center(0, 3));

    EXPECT_CALL(*window_controller, select_active_window(order[1]));
    press(*override_, XKB_KEY_Return);
}

TEST_F(OverviewSceneOverrideTest, EnterWithNothingHighlightedExitsWithoutChangingTheFocus)
{
    add_toplevel();

    auto const override_ = create();
    ASSERT_NE(nullptr, override_);

    EXPECT_CALL(*window_controller, select_active_window(_)).Times(0);
    press(*override_, XKB_KEY_Return);

    EXPECT_TRUE(delegate.exit_started);
}

TEST_F(OverviewSceneOverrideTest, ClosingAWindowKeepsTheHighlightOnTheWindowItWasOn)
{
    add_toplevel();
    add_toplevel();
    add_toplevel();
    auto const order = grid_order();

    auto const override_ = create();
    ASSERT_NE(nullptr, override_);

    press(*override_, XKB_KEY_Left);
    override_->handle_window_closed(order[0]);

    EXPECT_CALL(*window_controller, select_active_window(order[2]));
    press(*override_, XKB_KEY_Return);
}

TEST_F(OverviewSceneOverrideTest, ClosingTheHighlightedWindowClearsTheHighlight)
{
    add_toplevel();
    add_toplevel();
    auto const order = grid_order();

    auto const override_ = create();
    ASSERT_NE(nullptr, override_);

    press(*override_, XKB_KEY_Right);
    override_->handle_window_closed(order[0]);

    EXPECT_CALL(*window_controller, select_active_window(_)).Times(0);
    press(*override_, XKB_KEY_Return);
}

TEST_F(OverviewSceneOverrideTest, AWindowThatAppearsKeepsTheHighlightOnTheWindowItWasOn)
{
    add_toplevel();
    add_toplevel();
    auto const order = grid_order();

    auto const override_ = create();
    ASSERT_NE(nullptr, override_);

    press(*override_, XKB_KEY_Right);
    override_->handle_window_added(add_toplevel());

    EXPECT_CALL(*window_controller, select_active_window(order[0]));
    press(*override_, XKB_KEY_Return);
}

TEST_F(OverviewSceneOverrideTest, DownMovesTheHighlightToTheRowBelow)
{
    // Eight of these land as two rows of four.
    for (int i = 0; i < 8; ++i)
        add_toplevel();
    auto const order = grid_order();

    auto const override_ = create();
    ASSERT_NE(nullptr, override_);

    press(*override_, XKB_KEY_Right);
    press(*override_, XKB_KEY_Right);
    press(*override_, XKB_KEY_Down);

    EXPECT_CALL(*window_controller, select_active_window(order[5]));
    press(*override_, XKB_KEY_Return);
}

TEST_F(OverviewSceneOverrideTest, TheFocusedWindowStartsOutHighlighted)
{
    add_toplevel();
    auto const focused = add_toplevel();
    add_toplevel();
    compositor_state->focus_container(container_of(focused));

    auto const override_ = create();
    ASSERT_NE(nullptr, override_);
    override_->start();
    finish_animations();

    for (auto const& window : grid_order())
        EXPECT_NEAR(window == focused ? 1.f : REST_SCALE, drawn_scale(*override_, window), 0.001f);

    EXPECT_CALL(*window_controller, select_active_window(focused));
    press(*override_, XKB_KEY_Return);
}
