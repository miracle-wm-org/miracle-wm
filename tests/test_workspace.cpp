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

#define GLM_ENABLE_EXPERIMENTAL
#include "compositor_state.h"
#include "leaf_container.h"
#include "mock_container.h"
#include "mock_output.h"
#include "mock_output_factory.h"
#include "mock_shell_application_spawner.h"
#include "output_manager.h"
#include "parent_container.h"
#include "passthrough_server_action_queue.h"
#include "shell_application_manager.h"
#include "stub_configuration.h"
#include "stub_surface.h"
#include "stub_window_controller.h"
#include "window_controller.h"
#include "workspace.h"
#include "workspace_observer.h"
#include <glm/gtx/transform.hpp>
#include <gmock/gmock.h>
#include <gtest/gtest.h>

using namespace miracle;
using namespace testing;

namespace
{
const int OUTPUT_WIDTH = 1280;
const int OUTPUT_HEIGHT = 720;

const geom::Rectangle OUTPUT_SIZE {
    geom::Point(0, 0),
    geom::Size(OUTPUT_WIDTH, OUTPUT_HEIGHT)
};

const geom::Rectangle RESIZED_OUTPUT_SIZE {
    geom::Point(0, 0),
    geom::Size(800, 600)
};

const geom::Rectangle OTHER_OUTPUT_SIZE {
    geom::Point(OUTPUT_WIDTH, OUTPUT_HEIGHT),
    geom::Size(OUTPUT_WIDTH, OUTPUT_HEIGHT)
};

std::vector<std::shared_ptr<AbstractWorkspace>> empty_workspaces;
std::vector<miral::Zone> empty_app_zones;

std::shared_ptr<test::MockOutput> create_output(geom::Rectangle const& bounds)
{
    auto output = std::make_shared<NiceMock<test::MockOutput>>();
    ON_CALL(*output, get_area())
        .WillByDefault(ReturnRef(bounds));
    ON_CALL(*output, get_workspaces())
        .WillByDefault(Return(empty_workspaces));
    ON_CALL(*output, get_app_zones())
        .WillByDefault(ReturnRef(empty_app_zones));
    return output;
}
}

class WorkspaceTest : public Test
{
public:
    WorkspaceTest() :
        state(std::make_shared<CompositorState>()),
        output(create_output(OUTPUT_SIZE)),
        window_controller(std::make_shared<StubWindowController>(pairs)),
        shell_application_manager(std::make_shared<ShellApplicationManager>(
            std::make_unique<NiceMock<test::MockShellApplicationSpawner>>())),
        workspace(std::make_shared<Workspace>(
            shell_application_manager,
            output,
            0,
            0,
            "0",
            config,
            window_controller,
            state,
            registry,
            animator,
            plugin_manager))
    {
    }

    std::shared_ptr<LeafContainer> create_leaf(
        std::optional<std::shared_ptr<ParentContainer>> parent = std::nullopt,
        AbstractWorkspace* target_workspace = nullptr)
    {
        if (target_workspace == nullptr)
            target_workspace = workspace.get();
        miral::WindowSpecification spec;
        miral::ApplicationInfo app_info;
        auto const layout_parent = target_workspace->get_layout_container();
        spec = layout_parent->place_new_window(spec, std::nullopt);

        auto const surface = std::make_shared<test::StubSurface>();
        surfaces.push_back(surface);

        miral::Window const window(nullptr, surface);
        miral::WindowInfo const info(window, spec);
        auto leaf = layout_parent->confirm_window(window);
        pairs.push_back({ window, leaf, geom::Rectangle(), mir_window_state_restored, std::nullopt });

        state->add(std::dynamic_pointer_cast<WindowContainer>(leaf));
        leaf->on_focus_gained();
        state->focus_container(leaf);
        return Container::as_leaf(leaf);
    }

    /// A second workspace on the same output as [workspace], sharing its
    /// configuration and animator.
    std::shared_ptr<Workspace> create_sibling_workspace()
    {
        return std::make_shared<Workspace>(
            shell_application_manager,
            output,
            1,
            1,
            "1",
            config,
            window_controller,
            state,
            registry,
            animator,
            plugin_manager);
    }

    std::shared_ptr<CompositorState> state;
    std::vector<std::shared_ptr<test::StubSurface>> surfaces;
    std::vector<StubWindowData> pairs;
    std::shared_ptr<test::MockOutput> output;
    std::shared_ptr<StubWindowController> window_controller;
    std::shared_ptr<ShellApplicationManager> shell_application_manager;
    std::shared_ptr<test::StubConfiguration> config = std::make_shared<test::StubConfiguration>();
    std::shared_ptr<WorkspaceObserverRegistrar> registry = std::make_shared<WorkspaceObserverRegistrar>();
    std::shared_ptr<Animator> animator = std::make_shared<Animator>();
    std::shared_ptr<PluginManager> plugin_manager = make_null_plugin_manager();
    std::shared_ptr<Workspace> workspace;
};

TEST_F(WorkspaceTest, CanAddSingleWindowWithoutBorderAndGaps)
{
    auto leaf = create_leaf();
    ASSERT_EQ(leaf->get_logical_area().size, geom::Size(OUTPUT_WIDTH, OUTPUT_HEIGHT));
    ASSERT_EQ(leaf->get_logical_area().top_left, geom::Point(0, 0));
}

TEST_F(WorkspaceTest, CanAddTwoWindowsHorizontallyWithoutBorderAndGaps)
{
    auto leaf1 = create_leaf();
    auto leaf2 = create_leaf();

    ASSERT_EQ(leaf1->get_logical_area().size, geom::Size(OUTPUT_WIDTH / 2.f, OUTPUT_HEIGHT));
    ASSERT_EQ(leaf1->get_logical_area().top_left, geom::Point(0, 0));

    ASSERT_EQ(leaf2->get_logical_area().size, geom::Size(OUTPUT_WIDTH / 2.f, OUTPUT_HEIGHT));
    ASSERT_EQ(leaf2->get_logical_area().top_left, geom::Point(OUTPUT_WIDTH / 2.f, 0));
}

TEST_F(WorkspaceTest, CanAddTwoWindowsVerticallyWithoutBorderAndGaps)
{
    auto leaf1 = create_leaf();
    leaf1->request_vertical_layout();

    auto leaf2 = create_leaf();
    ASSERT_EQ(leaf1->get_logical_area().size, geom::Size(OUTPUT_WIDTH, OUTPUT_HEIGHT / 2.f));
    ASSERT_EQ(leaf1->get_logical_area().top_left, geom::Point(0, 0));

    ASSERT_EQ(leaf2->get_logical_area().size, geom::Size(OUTPUT_WIDTH, OUTPUT_HEIGHT / 2.f));
    ASSERT_EQ(leaf2->get_logical_area().top_left, geom::Point(0, OUTPUT_HEIGHT / 2.f));
}

TEST_F(WorkspaceTest, CanAddThreeWindowsHorizontallyWithoutBorderAndGaps)
{
    auto leaf1 = create_leaf();
    auto leaf2 = create_leaf();
    auto leaf3 = create_leaf();

    ASSERT_EQ(leaf1->get_logical_area().size, geom::Size(ceilf(OUTPUT_WIDTH / 3.f), OUTPUT_HEIGHT));
    ASSERT_EQ(leaf1->get_logical_area().top_left, geom::Point(0, 0));

    ASSERT_EQ(leaf2->get_logical_area().size, geom::Size(ceilf(OUTPUT_WIDTH / 3.f), OUTPUT_HEIGHT));
    ASSERT_EQ(leaf2->get_logical_area().top_left, geom::Point(ceilf(OUTPUT_WIDTH / 3.f), 0));

    ASSERT_EQ(leaf3->get_logical_area().size, geom::Size(floorf(OUTPUT_WIDTH / 3.f), OUTPUT_HEIGHT));
    ASSERT_EQ(leaf3->get_logical_area().top_left, geom::Point(floorf(OUTPUT_WIDTH * (2.f / 3.f)) + 1, 0));
}

TEST_F(WorkspaceTest, CanStartDraggingALeaf)
{
    auto leaf1 = create_leaf();
    ASSERT_TRUE(leaf1->drag_start());
}

TEST_F(WorkspaceTest, CanDragALeafToAPosition)
{
    auto leaf1 = create_leaf();
    leaf1->drag_start();
    leaf1->drag(50, 50);
    auto const& data = window_controller->get_window_data(leaf1);
    ASSERT_EQ(data.rectangle.top_left.x.as_int(), 50);
    ASSERT_EQ(data.rectangle.top_left.y.as_int(), 50);
}

TEST_F(WorkspaceTest, CanStopDraggingALeaf)
{
    auto leaf1 = create_leaf();
    leaf1->drag_start();
    leaf1->drag(50, 50);
    leaf1->drag_stop();
    auto const& data = window_controller->get_window_data(leaf1);
    ASSERT_EQ(data.rectangle.top_left.x.as_int(), 0);
    ASSERT_EQ(data.rectangle.top_left.y.as_int(), 0);
}

TEST_F(WorkspaceTest, CanMoveContainerToSibling)
{
    auto leaf1 = create_leaf();
    auto leaf2 = create_leaf();

    ASSERT_TRUE(leaf1->move_to(*leaf2));

    // Assert that leaf2 is in the first position
    ASSERT_EQ(leaf2->get_logical_area().top_left, geom::Point(0, 0));
    ASSERT_EQ(leaf1->get_logical_area().top_left, geom::Point(OUTPUT_WIDTH / 2.f, 0));
}

TEST_F(WorkspaceTest, CanMoveContainerToDifferentParent)
{
    auto leaf1 = create_leaf();
    auto leaf2 = create_leaf();
    leaf2->request_vertical_layout();
    auto leaf3 = create_leaf(leaf2->get_parent().lock());

    ASSERT_TRUE(leaf1->move_to(*leaf3));

    ASSERT_EQ(leaf2->get_logical_area().top_left, geom::Point(0, 0));
    ASSERT_EQ(leaf3->get_logical_area().top_left, geom::Point(0, ceilf(OUTPUT_HEIGHT / 3.f)));
    ASSERT_EQ(leaf1->get_logical_area().top_left, geom::Point(0, ceilf(OUTPUT_HEIGHT * (2.f / 3.f))));
    ASSERT_EQ(workspace->get_root()->num_children(), 3);
}

TEST_F(WorkspaceTest, CanMoveContainerToContainerInOtherTree)
{
    auto other_output = create_output(OTHER_OUTPUT_SIZE);
    auto const other = std::make_shared<Workspace>(
        shell_application_manager,
        other_output,
        1,
        1,
        "1",
        std::make_shared<test::StubConfiguration>(),
        window_controller,
        state,
        registry,
        animator,
        plugin_manager);
    auto leaf1 = create_leaf();
    auto leaf2 = create_leaf(std::nullopt, other.get());

    ASSERT_EQ(leaf1->get_workspace(), workspace);
    ASSERT_EQ(leaf2->get_workspace(), other);

    ASSERT_TRUE(leaf1->move_to(*leaf2));

    ASSERT_EQ(leaf2->get_workspace(), other);
}

TEST_F(WorkspaceTest, CanMoveContainerToTree)
{
    auto const other_output = create_output(OTHER_OUTPUT_SIZE);
    auto other = std::make_shared<Workspace>(
        shell_application_manager,
        other_output,
        1,
        1,
        "1",
        std::make_shared<test::StubConfiguration>(),
        window_controller,
        state,
        registry,
        animator,
        plugin_manager);
    auto leaf1 = create_leaf();

    ASSERT_EQ(leaf1->get_workspace(), workspace);
    ASSERT_TRUE(other->add_to_root(*leaf1));
    ASSERT_EQ(leaf1->get_workspace(), other);
    ASSERT_EQ(leaf1->get_logical_area(), OTHER_OUTPUT_SIZE);

    // The container must no longer be part of the workspace that it came from.
    ASSERT_EQ(workspace->get_root()->num_children(), 0);
    ASSERT_TRUE(workspace->is_empty());
}

TEST_F(WorkspaceTest, DraggedWindowsDoNotChangeTheirPositionWhenANewWindowIsAdded)
{
    auto leaf1 = create_leaf();
    leaf1->drag_start();
    leaf1->drag(100, 100);

    auto leaf2 = create_leaf();
    ASSERT_EQ(window_controller->get_window_data(leaf1).rectangle.top_left, mir::geometry::Point(100, 100));
}

TEST_F(WorkspaceTest, DraggedWindowsAreUnconstrained)
{
    auto leaf1 = create_leaf();
    leaf1->drag_start();
    ASSERT_EQ(window_controller->get_window_data(leaf1).clip, std::nullopt);
    leaf1->drag(100, 100);
    leaf1->drag_stop();
    ASSERT_EQ(window_controller->get_window_data(leaf1).clip, leaf1->get_visible_area());
}

TEST_F(WorkspaceTest, WorkspaceBoundsAreInitializedToOutputSizeWhenNoAppZonesArePresent)
{
    // Assert that the first tree (w/o app zones) is equal to the output size.
    ASSERT_EQ(workspace->get_root()->get_logical_area(), OUTPUT_SIZE);
}

TEST_F(WorkspaceTest, WorkspaceBoundsAreInitializedToFirstZoneSizeWhenAppZonesArePresent)
{
    auto output = std::make_shared<NiceMock<test::MockOutput>>();
    ON_CALL(*output, get_area())
        .WillByDefault(ReturnRef(OTHER_OUTPUT_SIZE));
    ON_CALL(*output, get_workspaces())
        .WillByDefault(Return(empty_workspaces));

    mir::geometry::Rectangle const zone_bounds(
        mir::geometry::Point(100, 100),
        mir::geometry::Size(500, 500));
    std::vector<miral::Zone> zones = { miral::Zone(zone_bounds) };
    ON_CALL(*output, get_app_zones())
        .WillByDefault(ReturnRef(zones));
    auto const other = std::make_shared<Workspace>(
        shell_application_manager,
        output,
        1,
        1,
        "1",
        std::make_shared<test::StubConfiguration>(),
        window_controller,
        state,
        registry,
        animator,
        plugin_manager);

    // Assert that the first tree (w/o app zones) is equal to the output size.
    ASSERT_EQ(other->get_root()->get_logical_area(), zone_bounds);
}

TEST_F(WorkspaceTest, GetWorkspaceJson)
{
    std::string const output_name = "test";
    EXPECT_CALL(*output, name)
        .WillOnce(ReturnRef(output_name));
    EXPECT_CALL(*output, active)
        .WillOnce(Return(workspace));

    auto const json = workspace->get_workspaces_json(true);
    EXPECT_THAT(json["num"], Eq(0));
    EXPECT_THAT(json["name"], Eq("0:0"));
    EXPECT_THAT(json["visible"], Eq(true));
    EXPECT_THAT(json["focused"], Eq(true));
    EXPECT_THAT(json["urgent"], Eq(false));
    EXPECT_THAT(json["output"], Eq("test"));
    EXPECT_THAT(json["policy"], Eq("tile"));
    EXPECT_THAT(json["rect"]["x"], Eq(0));
    EXPECT_THAT(json["rect"]["y"], Eq(0));
    EXPECT_THAT(json["rect"]["width"], Eq(OUTPUT_WIDTH));
    EXPECT_THAT(json["rect"]["height"], Eq(OUTPUT_HEIGHT));
}

TEST_F(WorkspaceTest, PlacementPolicyDefaultsToTile)
{
    EXPECT_THAT(workspace->placement_policy(), Eq(WindowPlacementPolicy::tile));
}

TEST_F(WorkspaceTest, CanSetPlacementPolicy)
{
    workspace->placement_policy(WindowPlacementPolicy::floating);
    EXPECT_THAT(workspace->placement_policy(), Eq(WindowPlacementPolicy::floating));
}

TEST_F(WorkspaceTest, GetWorkspaceJsonReportsTheFloatingPolicy)
{
    std::string const output_name = "test";
    EXPECT_CALL(*output, name)
        .WillOnce(ReturnRef(output_name));
    EXPECT_CALL(*output, active)
        .WillOnce(Return(workspace));

    workspace->placement_policy(WindowPlacementPolicy::floating);
    EXPECT_THAT(workspace->get_workspaces_json(true)["policy"], Eq("float"));
}

TEST_F(WorkspaceTest, ToJsonReportsThePlacementPolicy)
{
    std::string const output_name = "test-output";
    ON_CALL(*output, name()).WillByDefault(ReturnRef(output_name));

    workspace->placement_policy(WindowPlacementPolicy::floating);
    EXPECT_THAT(workspace->to_json(false)["policy"], Eq("float"));
}

TEST_F(WorkspaceTest, CanSetNum)
{
    workspace->num(2);
    EXPECT_THAT(workspace->num(), Eq(2));
}

TEST_F(WorkspaceTest, CanSetName)
{
    workspace->name("meow");
    EXPECT_THAT(workspace->name(), Eq("meow"));
}

TEST_F(WorkspaceTest, NotifiesWhenEmpty)
{
    class Observer : public NullWorkspaceObserver
    {
    public:
        MOCK_METHOD(void, on_workspace_empty, (uint32_t), (override));
    };

    auto const observer = std::make_shared<Observer>();
    registry->register_interest(observer);
    auto const leaf = create_leaf();
    EXPECT_CALL(*observer, on_workspace_empty);
    workspace->delete_container(leaf);
}

// ---- floating container (other_containers) lifecycle ----

TEST_F(WorkspaceTest, AddOtherContainer_MakesWorkspaceNonEmpty)
{
    auto container = std::make_shared<NiceMock<test::MockContainer>>();
    EXPECT_TRUE(workspace->is_empty());
    workspace->add_other_container(container, false);
    EXPECT_FALSE(workspace->is_empty());
}

TEST_F(WorkspaceTest, RemoveOtherContainer_EmptiesWorkspaceWhenTilingRootAlsoEmpty)
{
    auto container = std::make_shared<NiceMock<test::MockContainer>>();
    workspace->add_other_container(container, false);
    workspace->remove_other_container(container);
    EXPECT_TRUE(workspace->is_empty());
}

TEST_F(WorkspaceTest, DeleteOtherContainer_NotifiesEmpty)
{
    class Observer : public NullWorkspaceObserver
    {
    public:
        MOCK_METHOD(void, on_workspace_empty, (uint32_t), (override));
    };

    auto const observer = std::make_shared<Observer>();
    registry->register_interest(observer);

    auto container = std::make_shared<NiceMock<test::MockContainer>>();
    workspace->add_other_container(container, false);

    EXPECT_CALL(*observer, on_workspace_empty);
    workspace->delete_container(container);
}

TEST_F(WorkspaceTest, IsEmpty_FalseWhenTiledWindowExistsAlongsideOtherContainer)
{
    auto leaf = create_leaf();
    auto container = std::make_shared<NiceMock<test::MockContainer>>();
    workspace->add_other_container(container, false);
    EXPECT_FALSE(workspace->is_empty());
}

TEST_F(WorkspaceTest, IsEmpty_TrueInitially)
{
    EXPECT_TRUE(workspace->is_empty());
}

TEST_F(WorkspaceTest, ToJson_OtherContainerAppearsInFloatingNodes)
{
    std::string const output_name = "test-output";
    ON_CALL(*output, name()).WillByDefault(ReturnRef(output_name));

    auto container = std::make_shared<NiceMock<test::MockContainer>>();
    ON_CALL(*container, to_json(_)).WillByDefault(Return(nlohmann::json::object()));
    workspace->add_other_container(container, false);

    auto const j = workspace->to_json(false);
    EXPECT_EQ(j["floating_nodes"].size(), 1u);
    EXPECT_TRUE(j["nodes"].empty());
}

TEST_F(WorkspaceTest, RecalculateAreaIsDeferredWhileWorkspaceIsNotShown)
{
    create_leaf();

    // The workspace is not the active workspace on its output.
    ON_CALL(*output, get_area())
        .WillByDefault(ReturnRef(RESIZED_OUTPUT_SIZE));
    workspace->recalculate_area();

    ASSERT_EQ(workspace->get_root()->get_logical_area(), OUTPUT_SIZE);
}

TEST_F(WorkspaceTest, DeferredAreaChangeIsAppliedWhenWorkspaceIsShown)
{
    auto leaf = create_leaf();

    ON_CALL(*output, get_area())
        .WillByDefault(ReturnRef(RESIZED_OUTPUT_SIZE));
    workspace->recalculate_area();

    // The output makes us the active workspace before showing us.
    ON_CALL(*output, active())
        .WillByDefault(Return(workspace));
    workspace->show(geom::Point(0, 0));

    ASSERT_EQ(workspace->get_root()->get_logical_area(), RESIZED_OUTPUT_SIZE);
    ASSERT_EQ(leaf->get_logical_area(), RESIZED_OUTPUT_SIZE);
    ASSERT_EQ(window_controller->get_window_data(leaf).rectangle, leaf->get_visible_area());
}

TEST_F(WorkspaceTest, RecalculateAreaAppliesImmediatelyWhenWorkspaceIsShown)
{
    auto leaf = create_leaf();

    ON_CALL(*output, active())
        .WillByDefault(Return(workspace));
    ON_CALL(*output, get_area())
        .WillByDefault(ReturnRef(RESIZED_OUTPUT_SIZE));
    workspace->recalculate_area();

    ASSERT_EQ(workspace->get_root()->get_logical_area(), RESIZED_OUTPUT_SIZE);
    ASSERT_EQ(window_controller->get_window_data(leaf).rectangle, leaf->get_visible_area());
}

TEST_F(WorkspaceTest, ShowWithAnimationsDisabledResetsAlphaAndTransform)
{
    create_leaf();

    // Simulate the state a workspace is left in after an animated hide:
    // fully transparent and translated offscreen.
    workspace->alpha(0.f);
    workspace->transform(glm::translate(glm::mat4(1.f), glm::vec3(OUTPUT_WIDTH, 0, 0)));

    // Animations are disabled (StubConfiguration), so this takes the instant
    // path and must settle alpha/transform to their final shown values.
    workspace->show(geom::Point(OUTPUT_WIDTH, 0));

    EXPECT_EQ(workspace->alpha(), 1.f);
    EXPECT_EQ(workspace->transform(), glm::mat4(1.f));
}

TEST_F(WorkspaceTest, ShowingContainersPutsTheWindowsOfAHiddenWorkspaceBackIntoTheScene)
{
    auto leaf = create_leaf();
    workspace->hide(geom::Point(OUTPUT_WIDTH, 0));
    ASSERT_EQ(window_controller->get_window_data(leaf).state, mir_window_state_hidden);

    // How an effect forces a workspace that is not the active one into the
    // scene, without any of the focus handling of a real workspace switch.
    workspace->set_containers_shown(true);
    EXPECT_EQ(window_controller->get_window_data(leaf).state, mir_window_state_restored);

    workspace->set_containers_shown(false);
    EXPECT_EQ(window_controller->get_window_data(leaf).state, mir_window_state_hidden);
}

TEST_F(WorkspaceTest, ShowingContainersAppliesADeferredAreaRecalculation)
{
    auto leaf = create_leaf();
    workspace->set_containers_shown(false);

    // The workspace is not the active one and its windows are out of the scene,
    // so the recalculation is deferred rather than pushed at hidden clients.
    ON_CALL(*output, get_area())
        .WillByDefault(ReturnRef(RESIZED_OUTPUT_SIZE));
    workspace->recalculate_area();
    ASSERT_EQ(workspace->get_root()->get_logical_area(), OUTPUT_SIZE);

    workspace->set_containers_shown(true);
    EXPECT_EQ(workspace->get_root()->get_logical_area(), RESIZED_OUTPUT_SIZE);
    EXPECT_EQ(leaf->get_logical_area(), RESIZED_OUTPUT_SIZE);
}

TEST_F(WorkspaceTest, HideWithNoEndPointIsInstantEvenWhenAnimationsAreEnabled)
{
    config->animations_enabled = true;
    auto leaf = create_leaf();

    // An end of (0, 0) means "do not slide anywhere", which is how a caller that
    // has already animated this workspace off screen itself asks to have it put
    // away. The same convention [show] uses for its origin.
    workspace->hide(geom::Point(0, 0));

    EXPECT_EQ(window_controller->get_window_data(leaf).state, mir_window_state_hidden);
}

TEST_F(WorkspaceTest, HideWithAnEndPointAnimatesWhenAnimationsAreEnabled)
{
    config->animations_enabled = true;
    auto leaf = create_leaf();

    // Nothing drives the animator in this fixture, so an animated hide leaves
    // the windows exactly where they are: the containers are only hidden once
    // the animation completes.
    workspace->hide(geom::Point(OUTPUT_WIDTH, 0));

    EXPECT_EQ(window_controller->get_window_data(leaf).state, mir_window_state_restored);
}

TEST_F(WorkspaceTest, InstantShowCancelsAnInFlightAnimatedHide)
{
    config->animations_enabled = true;
    auto leaf = create_leaf();

    // The workspace starts sliding away, but is shown again (e.g. because it was
    // picked as the replacement when its sibling was moved to another output)
    // before that animation finishes.
    workspace->hide(geom::Point(OUTPUT_WIDTH, 0));
    workspace->show(geom::Point(0, 0));
    animator->tick(10.f);

    EXPECT_EQ(window_controller->get_window_data(leaf).state, mir_window_state_restored);
    EXPECT_EQ(workspace->alpha(), 1.f);
    EXPECT_EQ(workspace->transform(), glm::mat4(1.f));
}

TEST_F(WorkspaceTest, InstantHideCancelsAnInFlightAnimatedShow)
{
    config->animations_enabled = true;
    auto leaf = create_leaf();

    workspace->show(geom::Point(OUTPUT_WIDTH, 0));
    workspace->hide(geom::Point(0, 0));
    animator->tick(10.f);

    EXPECT_EQ(window_controller->get_window_data(leaf).state, mir_window_state_hidden);
}

namespace
{
/// A one second workspace switch that both slides and fades, so that a test
/// can tick partway through it and observe both a transform and an alpha.
AnimationDefinition slide_and_fade_animation()
{
    AnimationDefinition definition;
    definition.duration_seconds = 1.f;
    definition.data = {
        BuiltInAnimationDefinition { .type = BultInAnimationType::slide },
        BuiltInAnimationDefinition { .type = BultInAnimationType::fade }
    };
    return definition;
}
}

TEST_F(WorkspaceTest, WindowExcludedFromTransitionStaysPutWhileTheWorkspaceAnimates)
{
    config->animations_enabled = true;
    config->set_animation_definition(AnimateableEvent::workspace_switch, slide_and_fade_animation());
    auto const resident = create_leaf();
    auto const other = create_sibling_workspace();
    auto const moved = create_leaf(std::nullopt, other.get());

    // Setup: [workspace] has slid offscreen, as it would have when the user
    // switched away from it.
    workspace->hide(geom::Point(OUTPUT_WIDTH, 0));
    animator->tick(10.f);
    ASSERT_NE(workspace->transform(), glm::mat4(1.f));

    // Act: move [moved] onto [workspace] the way that CommandController does,
    // i.e. switch to the workspace and then graft the window into it.
    other->delete_container(moved);
    workspace->show(geom::Point(OUTPUT_WIDTH, 0));
    workspace->graft(moved);
    workspace->exclude_from_transition(moved);
    animator->tick(0.5f);

    // Expect: the rest of the workspace is mid-slide and mid-fade...
    ASSERT_NE(workspace->transform(), glm::mat4(1.f));
    ASSERT_LT(workspace->alpha(), 1.f);
    EXPECT_EQ(resident->get_workspace_transform(), workspace->transform());
    EXPECT_EQ(resident->get_alpha(), workspace->alpha());

    // ...but the moved window has stayed where it was, fully opaque.
    EXPECT_EQ(moved->get_workspace_transform(), glm::mat4(1.f));
    EXPECT_EQ(moved->get_alpha(), 1.f);

    // Expect: everything has settled once the transition completes.
    animator->tick(10.f);
    EXPECT_EQ(resident->get_workspace_transform(), glm::mat4(1.f));
    EXPECT_EQ(resident->get_alpha(), 1.f);
    EXPECT_EQ(moved->get_workspace_transform(), glm::mat4(1.f));
    EXPECT_EQ(moved->get_alpha(), 1.f);
}

TEST_F(WorkspaceTest, ExclusionFromTransitionDoesNotOutliveTheTransition)
{
    config->animations_enabled = true;
    config->set_animation_definition(AnimateableEvent::workspace_switch, slide_and_fade_animation());
    create_leaf();
    auto const other = create_sibling_workspace();
    auto const moved = create_leaf(std::nullopt, other.get());

    workspace->hide(geom::Point(OUTPUT_WIDTH, 0));
    animator->tick(10.f);
    other->delete_container(moved);
    workspace->show(geom::Point(OUTPUT_WIDTH, 0));
    workspace->graft(moved);
    workspace->exclude_from_transition(moved);
    animator->tick(10.f);

    // Act: switch away from the workspace that the window was moved to.
    workspace->hide(geom::Point(OUTPUT_WIDTH, 0));
    animator->tick(0.5f);

    // Expect: the window now leaves along with the rest of its workspace.
    ASSERT_NE(workspace->transform(), glm::mat4(1.f));
    EXPECT_EQ(moved->get_workspace_transform(), workspace->transform());
    EXPECT_EQ(moved->get_alpha(), workspace->alpha());
}

TEST_F(WorkspaceTest, ExclusionFromTransitionIsClearedWhenANewTransitionSupersedesIt)
{
    config->animations_enabled = true;
    config->set_animation_definition(AnimateableEvent::workspace_switch, slide_and_fade_animation());
    auto const other = create_sibling_workspace();
    auto const moved = create_leaf(std::nullopt, other.get());

    workspace->hide(geom::Point(OUTPUT_WIDTH, 0));
    animator->tick(10.f);
    other->delete_container(moved);
    workspace->show(geom::Point(OUTPUT_WIDTH, 0));
    workspace->graft(moved);
    workspace->exclude_from_transition(moved);
    animator->tick(0.25f);

    // Act: switch away again before the show has finished.
    workspace->hide(geom::Point(OUTPUT_WIDTH, 0));
    animator->tick(0.5f);

    ASSERT_NE(workspace->transform(), glm::mat4(1.f));
    EXPECT_EQ(moved->get_workspace_transform(), workspace->transform());
    EXPECT_EQ(moved->get_alpha(), workspace->alpha());
}

TEST_F(WorkspaceTest, ExcludingFromTransitionDoesNothingWhenNoTransitionIsInFlight)
{
    config->animations_enabled = true;
    config->set_animation_definition(AnimateableEvent::workspace_switch, slide_and_fade_animation());
    auto const leaf = create_leaf();

    // The workspace is offscreen and transparent after an animated hide.
    workspace->hide(geom::Point(OUTPUT_WIDTH, 0));
    animator->tick(10.f);
    auto const hidden_transform = leaf->get_workspace_transform();
    auto const hidden_alpha = leaf->get_alpha();
    ASSERT_NE(hidden_transform, glm::mat4(1.f));

    workspace->exclude_from_transition(leaf);

    EXPECT_EQ(leaf->get_workspace_transform(), hidden_transform);
    EXPECT_EQ(leaf->get_alpha(), hidden_alpha);
}

TEST_F(WorkspaceTest, SelectWindowPrefersTheLastSelectedContainer)
{
    auto const first = create_leaf();
    create_leaf();
    workspace->advise_focus_gained(first);
    window_controller->selected_windows.clear();

    workspace->select_window();

    ASSERT_THAT(window_controller->selected_windows, ElementsAre(first->window().value()));
}

TEST_F(WorkspaceTest, SelectWindowFallsBackToTheFirstWindowWhenNothingWasSelected)
{
    auto const first = create_leaf();
    create_leaf();
    window_controller->selected_windows.clear();

    workspace->select_window();

    ASSERT_THAT(window_controller->selected_windows, ElementsAre(first->window().value()));
}

TEST_F(WorkspaceTest, SelectWindowClearsFocusWhenTheWorkspaceIsEmpty)
{
    window_controller->selected_windows.clear();

    workspace->select_window();

    ASSERT_THAT(window_controller->selected_windows, ElementsAre(miral::Window()));
}

// ---- urgency ----

TEST_F(WorkspaceTest, UrgentIsFalseWhenNothingWantsAttention)
{
    create_leaf();
    EXPECT_FALSE(workspace->urgent());
}

TEST_F(WorkspaceTest, UrgentIsTrueWhenATiledWindowIsUrgent)
{
    create_leaf();
    auto const leaf = create_leaf();

    leaf->set_urgent(true);
    EXPECT_TRUE(workspace->urgent());

    leaf->set_urgent(false);
    EXPECT_FALSE(workspace->urgent());
}

TEST_F(WorkspaceTest, UrgentIsTrueWhenAFloatingWindowIsUrgent)
{
    auto const floating = std::make_shared<LeafContainer>(
        workspace,
        window_controller,
        geom::Rectangle {
            { 0,   0   },
            { 100, 100 }
    },
        config,
        workspace->get_root(),
        state);

    auto const surface = std::make_shared<test::StubSurface>();
    surfaces.push_back(surface);
    miral::Window const window(nullptr, surface);
    floating->associate_to_window(window);
    pairs.push_back({ window, floating, geom::Rectangle(), mir_window_state_restored, std::nullopt });

    workspace->add_other_container(floating, false);

    EXPECT_FALSE(workspace->urgent());

    floating->set_urgent(true);
    EXPECT_TRUE(workspace->urgent());
}

TEST_F(WorkspaceTest, ToJsonReportsUrgencyOfAFloatingContainer)
{
    std::string const output_name = "test-output";
    ON_CALL(*output, name()).WillByDefault(ReturnRef(output_name));

    auto const container = std::make_shared<NiceMock<test::MockContainer>>();
    ON_CALL(*container, to_json(_)).WillByDefault(Return(nlohmann::json({
        { "urgent", true }
    })));
    workspace->add_other_container(container, false);

    EXPECT_TRUE(workspace->to_json(false)["urgent"]);
}

/// A container is not obliged to report urgency at all, so the aggregation must
/// not index a key that may be missing.
TEST_F(WorkspaceTest, ToJsonIsNotUrgentWhenAContainerOmitsTheUrgentKey)
{
    std::string const output_name = "test-output";
    ON_CALL(*output, name()).WillByDefault(ReturnRef(output_name));

    auto const container = std::make_shared<NiceMock<test::MockContainer>>();
    ON_CALL(*container, to_json(_)).WillByDefault(Return(nlohmann::json::object()));
    workspace->add_other_container(container, false);

    EXPECT_FALSE(workspace->to_json(false)["urgent"]);
}

/// GET_WORKSPACES does not build the container tree, so it has to gather urgency
/// by walking the workspace instead of aggregating out of the child json.
TEST_F(WorkspaceTest, GetWorkspacesJsonReportsUrgency)
{
    std::string const output_name = "test-output";
    ON_CALL(*output, name()).WillByDefault(ReturnRef(output_name));

    auto const leaf = create_leaf();
    EXPECT_FALSE(workspace->get_workspaces_json(false)["urgent"]);

    leaf->set_urgent(true);
    EXPECT_TRUE(workspace->get_workspaces_json(false)["urgent"]);
}
