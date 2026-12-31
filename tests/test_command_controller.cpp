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

#include "animator.h"
#include "command_controller.h"
#include "drag_and_drop_service.h"
#include "mock_configuration.h"
#include "mock_container.h"
#include "mock_output.h"
#include "mock_output_factory.h"
#include "mock_parent_container.h"
#include "mock_session.h"
#include "mock_surface.h"
#include "mock_window_controller.h"
#include "mock_workspace.h"
#include "mode_observer.h"
#include "output_manager.h"
#include "parent_container.h"
#include "plugin_manager.h"
#include "scratchpad.h"
#include "stub_output_reassignment_scheduler.h"
#include "window_observer.h"
#include "workspace_manager.h"
#include "workspace_observer.h"
#include <gtest/gtest.h>
#include <memory>
#include <miracle/cpp/modifiers.h>
#include <miral/window_info.h>
#include <miral/window_specification.h>
#include <mutex>
#include <xkbcommon/xkbcommon-keysyms.h>

using namespace miracle;
using namespace testing;

namespace
{
class StubCommandControllerInterface : public CommandControllerInterface
{
public:
    void quit() override { quit_count++; }
    void restart() override { restart_count++; }

    int quit_count = 0;
    int restart_count = 0;
};
}

std::unique_ptr<NiceMock<test::MockOutputFactory>> create_output_factory(std::shared_ptr<AbstractOutput> const& output)
{
    auto output_factory = std::make_unique<NiceMock<test::MockOutputFactory>>();
    ON_CALL(*output_factory, create)
        .WillByDefault(Return(output));
    return output_factory;
}

class CommandControllerTest : public Test
{
public:
    CommandControllerTest() :
        CommandControllerTest(std::make_unique<StubCommandControllerInterface>())
    {
    }

    explicit CommandControllerTest(std::unique_ptr<StubCommandControllerInterface> stub_interface) :
        interface(stub_interface.get()),
        output_manager(std::make_shared<OutputManager>(create_output_factory(output), std::make_unique<test::StubOutputReassignmentScheduler>())),
        config(std::make_shared<NiceMock<test::MockConfig>>()),
        window_controller(std::make_shared<NiceMock<test::MockWindowController>>()),
        workspace_manager(std::make_shared<WorkspaceManager>(workspace_registry, config, output_manager)),
        scratchpad(std::make_shared<Scratchpad>(window_controller, output_manager)),
        command_controller(std::make_shared<CommandController>(
            config,
            state,
            window_controller,
            workspace_manager,
            mode_observer_registrar,
            std::move(stub_interface),
            scratchpad,
            output_manager,
            nullptr,
            nullptr,
            nullptr,
            nullptr,
            nullptr))
    {
        Mock::AllowLeak(output.get());
    }

    /// Owned by [command_controller].
    StubCommandControllerInterface* interface;
    std::shared_ptr<NiceMock<test::MockOutput>> output = std::make_shared<NiceMock<test::MockOutput>>();
    std::shared_ptr<OutputManager> output_manager;
    std::shared_ptr<test::MockConfig> config;
    std::shared_ptr<test::MockWindowController> window_controller;
    std::shared_ptr<WorkspaceObserverRegistrar> workspace_registry = std::make_shared<WorkspaceObserverRegistrar>();
    std::shared_ptr<WorkspaceManager> workspace_manager;
    std::shared_ptr<Scratchpad> scratchpad;
    std::shared_ptr<ModeObserverRegistrar> mode_observer_registrar = std::make_shared<ModeObserverRegistrar>();
    std::shared_ptr<CompositorState> state = std::make_shared<CompositorState>();
    std::shared_ptr<CommandController> command_controller;
};

MATCHER_P(GapsEq, expected, "")
{
    return arg == expected;
}

TEST_F(CommandControllerTest, SetInnerGapsSetsGlobalGaps)
{
    size_t constexpr TEST_GAP = 10;
    auto const gaps = Gaps { TEST_GAP, TEST_GAP, TEST_GAP, TEST_GAP };
    EXPECT_CALL(*config, override_inner_gaps(GapsEq(gaps)));
    command_controller->set_inner_gaps(TEST_GAP, GapsChangeType::set, false);
}

TEST_F(CommandControllerTest, SetInnerGapsAddsToGlobalGaps)
{
    size_t constexpr TEST_GAP = 5;
    Gaps constexpr initial_gaps { 10, 10, 10, 10 };
    EXPECT_CALL(*config, get_inner_gaps()).WillOnce(Return(initial_gaps));
    auto constexpr result = Gaps { 15, 15, 15, 15 };
    EXPECT_CALL(*config, override_inner_gaps(GapsEq(result))).Times(1);
    command_controller->set_inner_gaps(TEST_GAP, GapsChangeType::plus, false);
}

TEST_F(CommandControllerTest, SetInnerGapsSubtractsFromGlobalGaps)
{
    size_t constexpr TEST_GAP = 3;
    Gaps constexpr initial_gaps { 10, 10, 10, 10 };
    EXPECT_CALL(*config, get_inner_gaps()).WillOnce(Return(initial_gaps));

    auto constexpr result = Gaps { 7, 7, 7, 7 };
    EXPECT_CALL(*config, override_inner_gaps(GapsEq(result))).Times(1);
    command_controller->set_inner_gaps(TEST_GAP, GapsChangeType::minus, false);
}

TEST_F(CommandControllerTest, SetInnerGapsSetsWorkspaceGaps)
{
    size_t constexpr TEST_GAP = 8;
    std::vector<std::shared_ptr<AbstractWorkspace>> workspaces;
    auto const workspace = std::make_shared<NiceMock<test::MockWorkspace>>();
    Mock::AllowLeak(workspace.get());
    workspaces.push_back(workspace);

    EXPECT_CALL(*workspace, get_output()).WillRepeatedly(Return(output));
    EXPECT_CALL(*output, get_workspaces()).WillRepeatedly(Return(workspaces));
    EXPECT_CALL(*output, active()).WillRepeatedly(Return(workspace));

    output_manager->create("test", 1, geom::Rectangle({ 0, 0 }, { 1280, 920 }), *workspace_manager);
    output_manager->focus(output->id());

    auto constexpr result = Gaps { TEST_GAP, TEST_GAP, TEST_GAP, TEST_GAP };
    EXPECT_CALL(*workspace, inner_gaps(GapsEq(result)));
    command_controller->set_inner_gaps(TEST_GAP, GapsChangeType::set, true);
}

TEST_F(CommandControllerTest, SetOuterGapsSetsGlobalGaps)
{
    size_t constexpr TEST_GAP = 10;
    auto constexpr result = Gaps { TEST_GAP, TEST_GAP, TEST_GAP, TEST_GAP };
    EXPECT_CALL(*config, override_outer_gaps(GapsEq(result)));
    command_controller->set_outer_gaps(TEST_GAP, OuterGapsChange::outer, GapsChangeType::set, false);
}

TEST_F(CommandControllerTest, SetOuterGapsSetsHorizontalGaps)
{
    size_t constexpr TEST_GAP = 5;
    Gaps constexpr initial_gaps { 10, 10, 10, 10 };
    EXPECT_CALL(*config, get_outer_gaps()).WillOnce(Return(initial_gaps));
    auto constexpr result = Gaps { 10, 10, 5, 5 };
    EXPECT_CALL(*config, override_outer_gaps(GapsEq(result))).Times(1);
    command_controller->set_outer_gaps(TEST_GAP, OuterGapsChange::horizontal, GapsChangeType::set, false);
}

TEST_F(CommandControllerTest, SetOuterGapsAddsToVerticalGaps)
{
    size_t constexpr TEST_GAP = 3;
    Gaps constexpr initial_gaps { 10, 10, 10, 10 };
    EXPECT_CALL(*config, get_outer_gaps()).WillOnce(Return(initial_gaps));
    auto constexpr result = Gaps { 13, 13, 10, 10 };
    EXPECT_CALL(*config, override_outer_gaps(GapsEq(result))).Times(1);
    command_controller->set_outer_gaps(TEST_GAP, OuterGapsChange::vertical, GapsChangeType::plus, false);
}

TEST_F(CommandControllerTest, SetOuterGapsSetsWorkspaceGaps)
{
    size_t constexpr TEST_GAP = 8;
    std::vector<std::shared_ptr<AbstractWorkspace>> workspaces;
    auto const workspace = std::make_shared<NiceMock<test::MockWorkspace>>();
    Mock::AllowLeak(workspace.get());
    workspaces.push_back(workspace);

    EXPECT_CALL(*workspace, get_output()).WillRepeatedly(Return(output));
    EXPECT_CALL(*output, get_workspaces()).WillRepeatedly(Return(workspaces));
    EXPECT_CALL(*output, active()).WillRepeatedly(Return(workspace));

    output_manager->create("test", 1, geom::Rectangle({ 0, 0 }, { 1280, 920 }), *workspace_manager);
    output_manager->focus(output->id());

    auto constexpr result = Gaps { TEST_GAP, TEST_GAP, TEST_GAP, TEST_GAP };
    EXPECT_CALL(*workspace, outer_gaps(GapsEq(result)));
    command_controller->set_outer_gaps(TEST_GAP, OuterGapsChange::outer, GapsChangeType::set, true);
}

TEST_F(CommandControllerTest, CannotMoveActiveToSameWorkspaceByNumber)
{
    auto const container = std::make_shared<NiceMock<test::MockContainer>>();
    state->add(container);
    state->focus_container(container);

    std::vector<std::shared_ptr<AbstractWorkspace>> workspaces;
    EXPECT_CALL(*output, get_workspaces())
        .WillRepeatedly(Return(workspaces));

    output_manager->create("hello", 1, geom::Rectangle({ 0, 0 }, { 1280, 920 }), *workspace_manager);
    output_manager->focus(output->id());

    auto const workspace = std::make_shared<NiceMock<test::MockWorkspace>>();
    EXPECT_CALL(*container, get_workspace())
        .WillOnce(Return(workspace));
    EXPECT_CALL(*workspace, num())
        .WillOnce(Return(1));

    ASSERT_TRUE(command_controller->try_move_to_workspace({}, 1, true));
}

TEST_F(CommandControllerTest, CanGetAllMarks)
{
    auto const container1 = std::make_shared<NiceMock<test::MockContainer>>();
    auto const first_result = std::vector<std::string> { "a", "b", "c" };
    state->add(container1);
    state->focus_container(container1);
    EXPECT_CALL(*container1, get_marks())
        .WillOnce(ReturnRef(first_result));

    auto const container2 = std::make_shared<NiceMock<test::MockContainer>>();
    state->add(container2);
    state->focus_container(container2);
    auto const second_result = std::vector<std::string> { "a", "d", "e" };
    EXPECT_CALL(*container2, get_marks())
        .WillOnce(ReturnRef(second_result));

    auto const result = command_controller->get_all_marks();
    std::unordered_set<std::string> expected = { "a", "b", "c", "d", "e" };
    EXPECT_THAT(result, Eq(expected));
}

TEST_F(CommandControllerTest, CanRenameSelectedWorkspace)
{
    // Setup: Add an output to the output manager and mock a workspace such
    // that it is associated with the output
    std::vector<std::shared_ptr<AbstractWorkspace>> workspaces;
    EXPECT_CALL(*output, get_workspaces)
        .WillRepeatedly(Invoke([&workspaces]()
    { return workspaces; }));
    output_manager->create("hello", 1, geom::Rectangle({ 0, 0 }, { 1280, 920 }), *workspace_manager);

    auto const workspace = std::make_shared<NiceMock<test::MockWorkspace>>();
    Mock::AllowLeak(workspace.get());
    EXPECT_CALL(*workspace, id)
        .WillRepeatedly(Return(5));
    EXPECT_CALL(*workspace, num())
        .WillOnce(Return(1));
    std::optional<std::string> name = "hello";
    EXPECT_CALL(*workspace, name())
        .WillOnce(ReturnRef(name));
    EXPECT_CALL(*workspace, get_output())
        .WillRepeatedly(Return(output));
    EXPECT_CALL(*output, active())
        .WillRepeatedly(Return(workspace));
    workspaces.push_back(workspace);

    // Act: Rename the workspace and assert that it is getting the new name
    std::optional<std::string> const new_name = "hi";
    std::optional<int> constexpr new_num = 2;
    EXPECT_CALL(*workspace, num(new_num));
    EXPECT_CALL(*workspace, name(new_name));
    command_controller->rename_selected_workspace({ .number = 2,
        .name = "hi" });
}

TEST_F(CommandControllerTest, CanRenameExistingWorkspace)
{
    // Setup: Add an output to the output manager and mock a workspace such
    // that it is associated with the output
    std::vector<std::shared_ptr<AbstractWorkspace>> workspaces;
    EXPECT_CALL(*output, get_workspaces)
        .WillRepeatedly(Invoke([&workspaces]()
    { return workspaces; }));
    output_manager->create("hello", 1, geom::Rectangle({ 0, 0 }, { 1280, 920 }), *workspace_manager);

    auto const workspace = std::make_shared<NiceMock<test::MockWorkspace>>();
    Mock::AllowLeak(workspace.get());
    EXPECT_CALL(*workspace, id)
        .WillRepeatedly(Return(5));
    EXPECT_CALL(*workspace, num())
        .WillRepeatedly(Return(1));
    std::optional<std::string> name = "hello";
    EXPECT_CALL(*workspace, name())
        .WillRepeatedly(ReturnRef(name));
    EXPECT_CALL(*workspace, get_output())
        .WillRepeatedly(Return(output));
    EXPECT_CALL(*output, active())
        .WillRepeatedly(Return(nullptr));
    workspaces.push_back(workspace);

    // Act: Rename the workspace and assert that it is getting the new name
    std::optional<std::string> const new_name = "hi";
    std::optional<int> constexpr new_num = 2;
    EXPECT_CALL(*workspace, num(new_num));
    EXPECT_CALL(*workspace, name(new_name));
    command_controller->rename_existing_workspace(
        { .number = 1,
            .name = "hello" },
        { .number = 2,
            .name = "hi" });
}

TEST_F(CommandControllerTest, CanSetThePlacementPolicyOfTheFocusedWorkspace)
{
    std::vector<std::shared_ptr<AbstractWorkspace>> workspaces;
    EXPECT_CALL(*output, get_workspaces)
        .WillRepeatedly(Invoke([&workspaces]()
    { return workspaces; }));
    output_manager->create("hello", 1, geom::Rectangle({ 0, 0 }, { 1280, 920 }), *workspace_manager);

    auto const workspace = std::make_shared<NiceMock<test::MockWorkspace>>();
    Mock::AllowLeak(workspace.get());
    EXPECT_CALL(*workspace, get_output())
        .WillRepeatedly(Return(output));
    EXPECT_CALL(*output, active())
        .WillRepeatedly(Return(workspace));
    workspaces.push_back(workspace);

    EXPECT_CALL(*workspace, placement_policy(WindowPlacementPolicy::floating));
    EXPECT_TRUE(command_controller->set_workspace_placement_policy(std::nullopt, WindowPlacementPolicy::floating));
}

TEST_F(CommandControllerTest, CanSetThePlacementPolicyOfAWorkspaceByNumber)
{
    std::vector<std::shared_ptr<AbstractWorkspace>> workspaces;
    EXPECT_CALL(*output, get_workspaces)
        .WillRepeatedly(Invoke([&workspaces]()
    { return workspaces; }));
    output_manager->create("hello", 1, geom::Rectangle({ 0, 0 }, { 1280, 920 }), *workspace_manager);

    auto const workspace = std::make_shared<NiceMock<test::MockWorkspace>>();
    Mock::AllowLeak(workspace.get());
    EXPECT_CALL(*workspace, num())
        .WillRepeatedly(Return(1));
    EXPECT_CALL(*workspace, get_output())
        .WillRepeatedly(Return(output));
    EXPECT_CALL(*output, active())
        .WillRepeatedly(Return(nullptr));
    workspaces.push_back(workspace);

    // The name is not part of the identifier, so it must not take part in the match.
    EXPECT_CALL(*workspace, placement_policy(WindowPlacementPolicy::floating));
    EXPECT_TRUE(command_controller->set_workspace_placement_policy(
        WorkspaceIdentifier { .number = 1, .name = std::nullopt },
        WindowPlacementPolicy::floating));
}

TEST_F(CommandControllerTest, CanSetThePlacementPolicyOfAWorkspaceByName)
{
    std::vector<std::shared_ptr<AbstractWorkspace>> workspaces;
    EXPECT_CALL(*output, get_workspaces)
        .WillRepeatedly(Invoke([&workspaces]()
    { return workspaces; }));
    output_manager->create("hello", 1, geom::Rectangle({ 0, 0 }, { 1280, 920 }), *workspace_manager);

    auto const workspace = std::make_shared<NiceMock<test::MockWorkspace>>();
    Mock::AllowLeak(workspace.get());
    std::optional<std::string> name = "hello";
    EXPECT_CALL(*workspace, name())
        .WillRepeatedly(ReturnRef(name));
    EXPECT_CALL(*workspace, get_output())
        .WillRepeatedly(Return(output));
    EXPECT_CALL(*output, active())
        .WillRepeatedly(Return(nullptr));
    workspaces.push_back(workspace);

    EXPECT_CALL(*workspace, placement_policy(WindowPlacementPolicy::tile));
    EXPECT_TRUE(command_controller->set_workspace_placement_policy(
        WorkspaceIdentifier { .number = std::nullopt, .name = "hello" },
        WindowPlacementPolicy::tile));
}

TEST_F(CommandControllerTest, SetPlacementPolicyFailsWhenTheWorkspaceIsNotFound)
{
    std::vector<std::shared_ptr<AbstractWorkspace>> workspaces;
    EXPECT_CALL(*output, get_workspaces)
        .WillRepeatedly(Invoke([&workspaces]()
    { return workspaces; }));
    output_manager->create("hello", 1, geom::Rectangle({ 0, 0 }, { 1280, 920 }), *workspace_manager);

    auto const workspace = std::make_shared<NiceMock<test::MockWorkspace>>();
    Mock::AllowLeak(workspace.get());
    EXPECT_CALL(*workspace, num())
        .WillRepeatedly(Return(1));
    EXPECT_CALL(*workspace, get_output())
        .WillRepeatedly(Return(output));
    EXPECT_CALL(*output, active())
        .WillRepeatedly(Return(nullptr));
    workspaces.push_back(workspace);

    EXPECT_CALL(*workspace, placement_policy(_))
        .Times(0);
    EXPECT_FALSE(command_controller->set_workspace_placement_policy(
        WorkspaceIdentifier { .number = 7, .name = std::nullopt },
        WindowPlacementPolicy::floating));
}

TEST_F(CommandControllerTest, CannotResizeWhileNotInNormalOrResizingState)
{
    state->mode(WindowManagerMode::moving);

    auto const container = std::make_shared<NiceMock<test::MockContainer>>();
    state->add(container);
    state->focus_container(container);

    command_controller->try_toggle_resize_mode();
    EXPECT_THAT(state->mode(), Eq(WindowManagerMode::moving));
}

TEST_F(CommandControllerTest, CanToggleResizeModeToResizing)
{
    state->mode(WindowManagerMode::normal);

    auto const container = std::make_shared<NiceMock<test::MockContainer>>();
    state->add(container);
    state->focus_container(container);

    command_controller->try_toggle_resize_mode();
    EXPECT_THAT(state->mode(), Eq(WindowManagerMode::resizing));
}

TEST_F(CommandControllerTest, CanToggleResizeModeToNormal)
{
    state->mode(WindowManagerMode::resizing);

    auto const container = std::make_shared<NiceMock<test::MockContainer>>();
    state->add(container);
    state->focus_container(container);

    command_controller->try_toggle_resize_mode();
    EXPECT_THAT(state->mode(), Eq(WindowManagerMode::normal));
}

TEST_F(CommandControllerTest, ModeToJsonNamesEveryMode)
{
    // Every mode must have a name: an unhandled one makes GET_BINDING_STATE
    // log an error and return an empty object.
    for (size_t i = 0; i < static_cast<size_t>(WindowManagerMode::max); i++)
    {
        state->mode(static_cast<WindowManagerMode>(i));
        EXPECT_THAT(command_controller->mode_to_json(),
            Eq(nlohmann::json {
                { "name", BINDING_MODE_STRINGS[i] }
        }))
            << "mode " << i << " has no name";
    }
}

namespace
{
class RecordingModeObserver : public ModeObserver
{
public:
    void on_mode_changed(WindowManagerMode mode) override { modes.push_back(mode); }
    std::vector<WindowManagerMode> modes;
};
}

TEST_F(CommandControllerTest, LockEntersLockedMode)
{
    command_controller->lock();
    EXPECT_THAT(state->mode(), Eq(WindowManagerMode::locked));
    EXPECT_TRUE(command_controller->is_locked());
}

TEST_F(CommandControllerTest, LockAndUnlockAdviseModeObservers)
{
    auto const observer = std::make_shared<RecordingModeObserver>();
    mode_observer_registrar->register_interest(observer);

    command_controller->lock();
    command_controller->unlock();
    EXPECT_THAT(observer->modes, ElementsAre(WindowManagerMode::locked, WindowManagerMode::normal));
}

TEST_F(CommandControllerTest, SetModeCannotLeaveLockedMode)
{
    // e.g. an overview outro or the end of a drag finishing after the lock
    command_controller->lock();
    command_controller->set_mode(WindowManagerMode::normal);
    EXPECT_THAT(state->mode(), Eq(WindowManagerMode::locked));
}

TEST_F(CommandControllerTest, UnlockReturnsToNormalMode)
{
    state->mode(WindowManagerMode::resizing);
    command_controller->lock();
    command_controller->unlock();
    EXPECT_THAT(state->mode(), Eq(WindowManagerMode::normal));
    EXPECT_FALSE(command_controller->is_locked());
}

TEST_F(CommandControllerTest, UnlockDoesNothingWhenNotLocked)
{
    state->mode(WindowManagerMode::resizing);
    command_controller->unlock();
    EXPECT_THAT(state->mode(), Eq(WindowManagerMode::resizing));
}

TEST_F(CommandControllerTest, CannotToggleResizeModeWhileLocked)
{
    auto const container = std::make_shared<NiceMock<test::MockContainer>>();
    state->add(container);
    state->focus_container(container);
    command_controller->lock();

    command_controller->try_toggle_resize_mode();
    EXPECT_THAT(state->mode(), Eq(WindowManagerMode::locked));
}

TEST_F(CommandControllerTest, CannotToggleFullscreenWhileLocked)
{
    auto const container = std::make_shared<NiceMock<test::MockContainer>>();
    state->add(container);
    state->focus_container(container);
    command_controller->lock();

    EXPECT_CALL(*container, toggle_fullscreen()).Times(0);
    EXPECT_FALSE(command_controller->try_toggle_fullscreen({}));
}

TEST_F(CommandControllerTest, CannotSelectWorkspaceByIdWhileLocked)
{
    command_controller->lock();
    EXPECT_FALSE(command_controller->select_workspace_by_id(0, false));
}

TEST_F(CommandControllerTest, CannotQuitWhileLocked)
{
    command_controller->lock();
    EXPECT_FALSE(command_controller->quit());
    EXPECT_EQ(interface->quit_count, 0);
}

TEST_F(CommandControllerTest, CannotRestartWhileLocked)
{
    command_controller->lock();
    EXPECT_FALSE(command_controller->restart());
    EXPECT_EQ(interface->restart_count, 0);
}

TEST_F(CommandControllerTest, RestartRestartsRatherThanQuits)
{
    EXPECT_TRUE(command_controller->restart());
    EXPECT_EQ(interface->restart_count, 1);
    EXPECT_EQ(interface->quit_count, 0);
}

TEST_F(CommandControllerTest, CannotReloadConfigWhileLocked)
{
    command_controller->lock();
    EXPECT_CALL(*config, reload()).Times(0);
    EXPECT_FALSE(command_controller->reload_config());
}

// Fixture with two outputs to test cross-output workspace transfers
class TwoOutputCommandControllerTest : public Test
{
public:
    TwoOutputCommandControllerTest() :
        session(std::make_shared<NiceMock<test::MockSession>>()),
        surface(std::make_shared<NiceMock<test::MockSurface>>()),
        app(session),
        window(app, surface),
        stub_info(window, miral::WindowSpecification {})
    {
        Mock::AllowLeak(output1.get());
        Mock::AllowLeak(output2.get());
        Mock::AllowLeak(workspace1.get());
        Mock::AllowLeak(workspace2.get());

        ON_CALL(*output1, id()).WillByDefault(Return(1));
        ON_CALL(*output2, id()).WillByDefault(Return(2));

        // workspace1 belongs to output1, num=1, id=1
        ON_CALL(*workspace1, id()).WillByDefault(Return(1u));
        ON_CALL(*workspace1, num()).WillByDefault(Return(std::optional<int>(1)));
        ON_CALL(*workspace1, get_output()).WillByDefault(Return(std::static_pointer_cast<AbstractOutput>(output1)));

        // workspace2 belongs to output2, num=2, id=100 (avoids conflict with auto-created workspace ids)
        ON_CALL(*workspace2, id()).WillByDefault(Return(100u));
        ON_CALL(*workspace2, num()).WillByDefault(Return(std::optional<int>(2)));
        ON_CALL(*workspace2, get_output()).WillByDefault(Return(std::static_pointer_cast<AbstractOutput>(output2)));

        workspaces1.push_back(workspace1);
        workspaces2.push_back(workspace2);
        // ReturnPointee so that workspaces added by individual tests are visible.
        ON_CALL(*output1, get_workspaces()).WillByDefault(ReturnPointee(&workspaces1));
        ON_CALL(*output2, get_workspaces()).WillByDefault(ReturnPointee(&workspaces2));
        ON_CALL(*output1, active()).WillByDefault(Return(workspace1));
        ON_CALL(*output2, active()).WillByDefault(Return(workspace2));
        ON_CALL(*output1, advise_workspace_active(_, _, _)).WillByDefault(Return(true));
        ON_CALL(*output2, advise_workspace_active(_, _, _)).WillByDefault(Return(true));

        // Wiring needed when a container is actually constructed (create_container ->
        // FreestyleWindowContainer -> associate_to_window reads the output geometry/transform).
        ON_CALL(*output1, get_area()).WillByDefault(ReturnRef(output1_area));
        ON_CALL(*output2, get_area()).WillByDefault(ReturnRef(output2_area));
        ON_CALL(*output1, get_transform()).WillByDefault(Return(glm::mat4(1.f)));
        ON_CALL(*output2, get_transform()).WillByDefault(Return(glm::mat4(1.f)));
        ON_CALL(*workspace1, transform()).WillByDefault(Return(glm::mat4(1.f)));
        ON_CALL(*workspace2, transform()).WillByDefault(Return(glm::mat4(1.f)));

        auto factory = std::make_unique<NiceMock<test::MockOutputFactory>>();
        EXPECT_CALL(*factory, create)
            .WillOnce(Return(output1))
            .WillOnce(Return(output2));

        output_manager = std::make_shared<OutputManager>(std::move(factory), std::make_unique<test::StubOutputReassignmentScheduler>());
        config = std::make_shared<NiceMock<test::MockConfig>>();
        window_controller = std::make_shared<NiceMock<test::MockWindowController>>();
        workspace_registry = std::make_shared<WorkspaceObserverRegistrar>();
        workspace_manager = std::make_shared<WorkspaceManager>(workspace_registry, config, output_manager);
        scratchpad = std::make_shared<Scratchpad>(window_controller, output_manager);

        // Needed by create_container when it actually constructs a FreestyleWindowContainer.
        ON_CALL(*config, get_border_config()).WillByDefault(ReturnRef(border_config));
        ON_CALL(*window_controller, info_for(An<miral::Window const&>()))
            .WillByDefault(ReturnRef(stub_info));

        command_controller = std::make_shared<CommandController>(
            config,
            state,
            window_controller,
            workspace_manager,
            mode_observer_registrar,
            std::make_unique<StubCommandControllerInterface>(),
            scratchpad,
            output_manager,
            animator,
            nullptr,
            window_observer_registrar,
            nullptr,
            make_null_plugin_manager());

        output_manager->create("output1", 1, geom::Rectangle({ 0, 0 }, { 1280, 720 }), *workspace_manager);
        output_manager->create("output2", 2, geom::Rectangle({ 1280, 0 }, { 1280, 720 }), *workspace_manager);
        output_manager->focus(1);
    }

    std::shared_ptr<NiceMock<test::MockOutput>> output1 = std::make_shared<NiceMock<test::MockOutput>>();
    std::shared_ptr<NiceMock<test::MockOutput>> output2 = std::make_shared<NiceMock<test::MockOutput>>();
    std::shared_ptr<NiceMock<test::MockWorkspace>> workspace1 = std::make_shared<NiceMock<test::MockWorkspace>>();
    std::shared_ptr<NiceMock<test::MockWorkspace>> workspace2 = std::make_shared<NiceMock<test::MockWorkspace>>();
    std::vector<std::shared_ptr<AbstractWorkspace>> workspaces1;
    std::vector<std::shared_ptr<AbstractWorkspace>> workspaces2;
    std::shared_ptr<OutputManager> output_manager;
    std::shared_ptr<test::MockConfig> config;
    std::shared_ptr<test::MockWindowController> window_controller;
    std::shared_ptr<WorkspaceObserverRegistrar> workspace_registry;
    std::shared_ptr<WorkspaceManager> workspace_manager;
    std::shared_ptr<Scratchpad> scratchpad;
    std::shared_ptr<ModeObserverRegistrar> mode_observer_registrar = std::make_shared<ModeObserverRegistrar>();
    std::shared_ptr<CompositorState> state = std::make_shared<CompositorState>();
    std::shared_ptr<Animator> animator = std::make_shared<Animator>();
    std::shared_ptr<WindowObserverRegistrar> window_observer_registrar = std::make_shared<WindowObserverRegistrar>();
    geom::Rectangle output1_area {
        { 0,    0   },
        { 1280, 720 }
    };
    geom::Rectangle output2_area {
        { 1280, 0   },
        { 1280, 720 }
    };
    BorderConfig border_config {};
    std::shared_ptr<test::MockSession> session;
    std::shared_ptr<test::MockSurface> surface;
    miral::Application app;
    miral::Window window;
    miral::WindowInfo stub_info;
    std::shared_ptr<CommandController> command_controller;
};

TEST_F(TwoOutputCommandControllerTest, MoveContainerToWorkspaceOnDifferentOutput)
{
    auto const container = std::make_shared<NiceMock<test::MockContainer>>();
    Mock::AllowLeak(container.get());
    state->add(container);
    state->focus_container(container);

    ON_CALL(*container, get_output()).WillByDefault(Return(std::static_pointer_cast<AbstractOutput>(output1)));
    ON_CALL(*container, get_workspace()).WillByDefault(Return(workspace1));

    // Container must be removed from output1 and grafted onto output2
    auto const base_container = std::static_pointer_cast<Container>(container);
    EXPECT_CALL(*output1, delete_container(base_container));
    EXPECT_CALL(*output2, graft(base_container));

    ASSERT_TRUE(command_controller->try_move_to_workspace({}, 2, false));
}

TEST_F(TwoOutputCommandControllerTest, MovedContainerIsExcludedFromItsNewWorkspacesSwitchAnimation)
{
    auto const container = std::make_shared<NiceMock<test::MockContainer>>();
    Mock::AllowLeak(container.get());
    state->add(container);
    state->focus_container(container);

    ON_CALL(*container, get_output()).WillByDefault(Return(std::static_pointer_cast<AbstractOutput>(output1)));
    ON_CALL(*container, get_workspace()).WillByDefault(Return(workspace1));

    // Grafting the container onto output2 places it on workspace2.
    auto const base_container = std::static_pointer_cast<Container>(container);
    EXPECT_CALL(*output2, graft(base_container))
        .WillOnce([&](std::shared_ptr<Container> const&)
    {
        ON_CALL(*container, get_workspace()).WillByDefault(Return(workspace2));
    });

    // The window is already on screen, so it must not take part in the
    // animation of the workspace that it is joining.
    EXPECT_CALL(*workspace2, exclude_from_transition(base_container));
    EXPECT_CALL(*workspace1, exclude_from_transition(_)).Times(0);

    ASSERT_TRUE(command_controller->try_move_to_workspace({}, 2, false));

    // The fixture's mocks are leaked, so their expectations would never be
    // verified on destruction.
    EXPECT_TRUE(Mock::VerifyAndClearExpectations(workspace1.get()));
    EXPECT_TRUE(Mock::VerifyAndClearExpectations(workspace2.get()));
}

// ---- try_select: focusing a container switches to its workspace (#987) ----

namespace
{
class RecordingWorkspaceFocusObserver : public NullWorkspaceObserver
{
public:
    void on_workspace_focused(std::optional<uint32_t> old, uint32_t next) override
    {
        focused.emplace_back(old, next);
    }

    std::vector<std::pair<std::optional<uint32_t>, uint32_t>> focused;
};
}

TEST_F(TwoOutputCommandControllerTest, TrySelectActivatesTheContainersHiddenWorkspaceBeforeSelectingIt)
{
    // A second workspace on output1 that is not currently shown.
    auto const hidden_workspace = std::make_shared<NiceMock<test::MockWorkspace>>();
    Mock::AllowLeak(hidden_workspace.get());
    ON_CALL(*hidden_workspace, id()).WillByDefault(Return(200u));
    ON_CALL(*hidden_workspace, num()).WillByDefault(Return(std::optional<int>(3)));
    ON_CALL(*hidden_workspace, get_output()).WillByDefault(Return(std::static_pointer_cast<AbstractOutput>(output1)));
    workspaces1.push_back(hidden_workspace);

    auto const container = std::make_shared<NiceMock<test::MockContainer>>();
    Mock::AllowLeak(container.get());
    ON_CALL(*container, window()).WillByDefault(Return(window));
    ON_CALL(*container, get_workspace()).WillByDefault(Return(hidden_workspace));
    state->add(container);

    // The workspace must be shown before the window is selected, otherwise the
    // policy refuses to focus a window on a hidden workspace.
    {
        InSequence seq;
        EXPECT_CALL(*output1, advise_workspace_active(_, 200u, _)).WillOnce(Return(true));
        EXPECT_CALL(*window_controller, select_active_window(window));
    }

    EXPECT_TRUE(command_controller->try_select({ ContainerScope::from_container(container) }));

    EXPECT_TRUE(Mock::VerifyAndClearExpectations(output1.get()));
    EXPECT_TRUE(Mock::VerifyAndClearExpectations(window_controller.get()));
}

TEST_F(TwoOutputCommandControllerTest, TrySelectFocusesTheOutputOfTheContainersWorkspace)
{
    ASSERT_THAT(output_manager->focused(), Eq(output1));

    // workspace2 is already shown on output2, but output1 is focused.
    auto const container = std::make_shared<NiceMock<test::MockContainer>>();
    Mock::AllowLeak(container.get());
    ON_CALL(*container, window()).WillByDefault(Return(window));
    ON_CALL(*container, get_workspace()).WillByDefault(Return(workspace2));
    state->add(container);

    EXPECT_CALL(*window_controller, select_active_window(window));

    EXPECT_TRUE(command_controller->try_select({ ContainerScope::from_container(container) }));
    EXPECT_THAT(output_manager->focused(), Eq(output2));

    EXPECT_TRUE(Mock::VerifyAndClearExpectations(window_controller.get()));
}

TEST_F(TwoOutputCommandControllerTest, TrySelectDoesNotRefocusTheWorkspaceWhenItIsAlreadyActiveOnTheFocusedOutput)
{
    auto const observer = std::make_shared<RecordingWorkspaceFocusObserver>();
    workspace_registry->register_interest(observer);

    auto const container = std::make_shared<NiceMock<test::MockContainer>>();
    Mock::AllowLeak(container.get());
    ON_CALL(*container, window()).WillByDefault(Return(window));
    ON_CALL(*container, get_workspace()).WillByDefault(Return(workspace1));
    state->add(container);

    EXPECT_CALL(*output1, advise_workspace_active(_, _, _)).Times(0);
    EXPECT_CALL(*window_controller, select_active_window(window));

    EXPECT_TRUE(command_controller->try_select({ ContainerScope::from_container(container) }));

    // No redundant workspace focus event is sent to IPC clients.
    EXPECT_THAT(observer->focused, IsEmpty());
    EXPECT_THAT(output_manager->focused(), Eq(output1));

    EXPECT_TRUE(Mock::VerifyAndClearExpectations(output1.get()));
    EXPECT_TRUE(Mock::VerifyAndClearExpectations(window_controller.get()));
    workspace_registry->unregister_interest(observer.get());
}

TEST_F(TwoOutputCommandControllerTest, TrySelectSelectsAContainerThatHasNoWorkspace)
{
    // e.g. a container that lives in the scratchpad
    auto const container = std::make_shared<NiceMock<test::MockContainer>>();
    Mock::AllowLeak(container.get());
    ON_CALL(*container, window()).WillByDefault(Return(window));
    ON_CALL(*container, get_workspace()).WillByDefault(Return(nullptr));
    state->add(container);

    EXPECT_CALL(*output1, advise_workspace_active(_, _, _)).Times(0);
    EXPECT_CALL(*output2, advise_workspace_active(_, _, _)).Times(0);
    EXPECT_CALL(*window_controller, select_active_window(window));

    EXPECT_TRUE(command_controller->try_select({ ContainerScope::from_container(container) }));
    EXPECT_THAT(output_manager->focused(), Eq(output1));

    EXPECT_TRUE(Mock::VerifyAndClearExpectations(output1.get()));
    EXPECT_TRUE(Mock::VerifyAndClearExpectations(output2.get()));
    EXPECT_TRUE(Mock::VerifyAndClearExpectations(window_controller.get()));
}

// ---- create_container: window is placed on its requested output ----

TEST_F(TwoOutputCommandControllerTest, FreestyleWindowIsPlacedOnRequestedOutput)
{
    miral::WindowSpecification spec;
    spec.output_id() = 2;
    miral::WindowInfo info(window, spec);

    AllocationHint hint;
    hint.container_type = AllocationType::freestyle;

    // The window asked for output 2, so it must land on output 2's active workspace,
    // not on the focused output (output 1).
    EXPECT_CALL(*workspace2, add_other_container(_, _));
    EXPECT_CALL(*workspace1, add_other_container(_, _)).Times(0);

    ASSERT_NE(command_controller->create_container(info, hint), nullptr);
}

TEST_F(TwoOutputCommandControllerTest, FreestyleWindowWithUnknownOutputFallsBackToFocusedOutput)
{
    miral::WindowSpecification spec;
    spec.output_id() = 999; // no live output has this id
    miral::WindowInfo info(window, spec);

    AllocationHint hint;
    hint.container_type = AllocationType::freestyle;

    // The requested output does not exist, so we fall back to the focused output
    // (output 1) instead of dereferencing a null output.
    EXPECT_CALL(*workspace1, add_other_container(_, _));
    EXPECT_CALL(*workspace2, add_other_container(_, _)).Times(0);

    ASSERT_NE(command_controller->create_container(info, hint), nullptr);
}

TEST_F(TwoOutputCommandControllerTest, FreestyleWindowWithoutRequestedOutputUsesFocusedOutput)
{
    miral::WindowInfo info(window, miral::WindowSpecification {}); // no requested output

    AllocationHint hint;
    hint.container_type = AllocationType::freestyle;

    EXPECT_CALL(*workspace1, add_other_container(_, _));
    EXPECT_CALL(*workspace2, add_other_container(_, _)).Times(0);

    ASSERT_NE(command_controller->create_container(info, hint), nullptr);
}

// ---- create_container: depth layer of freestyle windows ----

TEST_F(TwoOutputCommandControllerTest, FreestyleWindowIsAlwaysOnTop)
{
    miral::WindowInfo info(window, miral::WindowSpecification {});

    AllocationHint hint;
    hint.container_type = AllocationType::freestyle;

    EXPECT_CALL(*window_controller, modify(_, Truly([](miral::WindowSpecification const& spec)
    {
        return spec.depth_layer() && spec.depth_layer().value() == mir_depth_layer_always_on_top;
    })));

    ASSERT_NE(command_controller->create_container(info, hint), nullptr);
}

TEST_F(TwoOutputCommandControllerTest, FreestyleWindowOpenedFullscreenIsAbovePanels)
{
    miral::WindowSpecification requested;
    requested.state() = mir_window_state_fullscreen;
    miral::WindowInfo info(window, requested);

    AllocationHint hint;
    hint.container_type = AllocationType::freestyle;

    EXPECT_CALL(*window_controller, modify(_, Truly([](miral::WindowSpecification const& spec)
    {
        return spec.depth_layer() && spec.depth_layer().value() == mir_depth_layer_above;
    })));

    ASSERT_NE(command_controller->create_container(info, hint), nullptr);
}

TEST_F(TwoOutputCommandControllerTest, FreestyleWindowOpenedFullscreenOnHiddenWorkspaceIsAbovePanels)
{
    miral::WindowSpecification requested;
    requested.state() = mir_window_state_fullscreen;
    miral::WindowInfo info(window, requested);

    AllocationHint hint;
    hint.container_type = AllocationType::freestyle;

    // Adding a container to a hidden workspace hides its window.
    ON_CALL(*workspace1, add_other_container(_, _)).WillByDefault([&](auto const&, bool)
    {
        miral::WindowSpecification hidden;
        hidden.state() = mir_window_state_hidden;
        info = miral::WindowInfo(window, hidden);
    });
    EXPECT_CALL(*window_controller, modify(_, Truly([](miral::WindowSpecification const& spec)
    {
        return spec.depth_layer() && spec.depth_layer().value() == mir_depth_layer_above;
    })));

    ASSERT_NE(command_controller->create_container(info, hint), nullptr);
}

// ---- toggle_floating ----

TEST_F(TwoOutputCommandControllerTest, ToggleFloatingPinnedWindowTilesOntoFocusedWorkspace)
{
    // A pinned window has been detached from its workspace, so it has none.
    auto const container = std::make_shared<NiceMock<test::MockContainer>>();
    Mock::AllowLeak(container.get());
    ON_CALL(*container, window()).WillByDefault(Return(window));
    ON_CALL(*container, pinned()).WillByDefault(Return(true));
    ON_CALL(*container, get_workspace()).WillByDefault(Return(nullptr));
    state->add(container);
    state->focus_container(container);

    auto const root = std::make_shared<ParentContainer>(
        nullptr, state, window_controller, config, output1_area, workspace1, nullptr);
    ON_CALL(*workspace1, get_root()).WillByDefault(Return(root));

    // Unfloating must land the window in the focused output's active workspace.
    EXPECT_CALL(*workspace1, get_root()).Times(AtLeast(1));
    EXPECT_CALL(*workspace2, get_root()).Times(0);

    EXPECT_TRUE(command_controller->toggle_floating({}));
    EXPECT_EQ(root->num_children(), 1u);

    // The real tiled leaf and its root hold these through reference cycles.
    Mock::AllowLeak(config.get());
    Mock::AllowLeak(window_controller.get());
}

TEST_F(TwoOutputCommandControllerTest, ToggleFloatingRejectsNonFloatableWindow)
{
    // Shell components (panels, launchers, popups) report that they are not floatable.
    auto const container = std::make_shared<NiceMock<test::MockContainer>>();
    ON_CALL(*container, window()).WillByDefault(Return(window));
    ON_CALL(*container, is_floatable()).WillByDefault(Return(false));
    ON_CALL(*container, get_workspace()).WillByDefault(Return(nullptr));
    state->add(container);
    state->focus_container(container);

    // The window must not be tiled onto any workspace.
    EXPECT_CALL(*workspace1, get_root()).Times(0);
    EXPECT_CALL(*workspace2, get_root()).Times(0);
    EXPECT_CALL(*window_controller, modify(_, _)).Times(0);

    EXPECT_FALSE(command_controller->toggle_floating({}));
}

// ---- try_move_to_scratchpad ----

TEST_F(CommandControllerTest, MoveToScratchpad_DetachesFloatingWindow)
{
    auto const container = std::make_shared<NiceMock<test::MockContainer>>();
    state->add(container);
    state->focus_container(container);

    EXPECT_CALL(*container, set_workspace(std::shared_ptr<AbstractWorkspace>(nullptr)));
    EXPECT_TRUE(command_controller->try_move_to_scratchpad({}));
    EXPECT_TRUE(scratchpad->contains(container));
}

TEST_F(CommandControllerTest, MoveToScratchpad_RejectsNonFloatableWindow)
{
    auto const container = std::make_shared<NiceMock<test::MockContainer>>();
    ON_CALL(*container, is_floatable()).WillByDefault(Return(false));
    state->add(container);
    state->focus_container(container);

    EXPECT_CALL(*container, set_workspace(_)).Times(0);
    EXPECT_FALSE(command_controller->try_move_to_scratchpad({}));
    EXPECT_FALSE(scratchpad->contains(container));
}

TEST_F(CommandControllerTest, MoveToScratchpad_RejectsNonWindowContainers)
{
    auto const parent = std::make_shared<NiceMock<test::MockParentContainer>>();
    state->focus_container(parent);

    EXPECT_CALL(*parent, set_workspace(_)).Times(0);
    EXPECT_FALSE(command_controller->try_move_to_scratchpad({}));
    EXPECT_FALSE(scratchpad->contains(parent));
}

// ---- try_toggle_fullscreen ----

TEST_F(CommandControllerTest, TryToggleFullscreen_CallsToggleOnFocusedContainer)
{
    auto const container = std::make_shared<NiceMock<test::MockContainer>>();
    state->add(container);
    state->focus_container(container);

    EXPECT_CALL(*container, toggle_fullscreen()).WillOnce(Return(true));
    EXPECT_TRUE(command_controller->try_toggle_fullscreen({}));
}

TEST_F(CommandControllerTest, TryToggleFullscreen_ReturnsFalse_WhenNoFocusedContainer)
{
    // No container added or focused — scope is empty and focused_container() returns nullptr
    EXPECT_FALSE(command_controller->try_toggle_fullscreen({}));
}

TEST_F(CommandControllerTest, TryToggleFullscreen_ReturnsFalse_WhenNotInNormalMode)
{
    auto const container = std::make_shared<NiceMock<test::MockContainer>>();
    state->add(container);
    state->focus_container(container);
    state->mode(WindowManagerMode::moving);

    EXPECT_CALL(*container, toggle_fullscreen()).Times(0);
    EXPECT_FALSE(command_controller->try_toggle_fullscreen({}));
}

TEST_F(CommandControllerTest, KeyBindingsJson)
{
    std::vector<KeyBindingInfo> const bindings = {
        { .source = KeyBindingSource::custom,
         .action = mir_keyboard_action_down,
         .configured_modifiers = miracle_input_event_modifier_default,
         .modifiers = mir_input_event_modifier_meta,
         .keysym = XKB_KEY_x,
         .default_key_command = DefaultKeyCommand::MAX,
         .command = "echo Hi",
         .allow_on_lockscreen = true },
        { .source = KeyBindingSource::built_in_override,
         .action = mir_keyboard_action_down,
         .configured_modifiers = miracle_input_event_modifier_default,
         .modifiers = mir_input_event_modifier_meta,
         .keysym = XKB_KEY_Escape,
         .default_key_command = DefaultKeyCommand::Terminal,
         .command = "" },
        { .source = KeyBindingSource::built_in_default,
         .action = mir_keyboard_action_down,
         .configured_modifiers = miracle_input_event_modifier_default,
         .modifiers = mir_input_event_modifier_meta,
         .keysym = XKB_KEY_Return,
         .default_key_command = DefaultKeyCommand::Terminal,
         .command = "" }
    };
    EXPECT_CALL(*config, describe_key_bindings)
        .WillOnce(Return(bindings));
    EXPECT_CALL(*config, get_primary_modifier)
        .WillRepeatedly(Return(mir_input_event_modifier_meta));

    auto const result_json = command_controller->key_bindings_json();
    EXPECT_THAT(result_json["primary_modifier"]["modifiers"], Eq(nlohmann::json::array({ "meta" })));
    EXPECT_THAT(result_json["primary_modifier"]["modifier_mask"], Eq(mir_input_event_modifier_meta));

    auto const& keybinds = result_json["keybinds"];
    ASSERT_THAT(keybinds.size(), Eq(3u));

    // Emitted in match-attempt order: custom, then override, then default. Exactly
    // one of `action` / `command` is non-null on every entry; which of the three
    // internal tables a binding came from is not reported.
    EXPECT_THAT(keybinds[0]["command"], Eq("echo Hi"));
    EXPECT_TRUE(keybinds[0]["action"].is_null());
    EXPECT_THAT(keybinds[0]["xkb_keysym"], Eq(XKB_KEY_x));
    EXPECT_THAT(keybinds[0]["xkb_keysym_name"], Eq("x"));
    EXPECT_THAT(keybinds[0]["keyboard_action"], Eq("down"));
    EXPECT_THAT(keybinds[0]["allow_on_lockscreen"], Eq(true));

    EXPECT_THAT(keybinds[1]["action"], Eq("terminal"));
    EXPECT_TRUE(keybinds[1]["command"].is_null());
    EXPECT_THAT(keybinds[1]["xkb_keysym_name"], Eq("Escape"));
    EXPECT_TRUE(keybinds[1]["allow_on_lockscreen"].is_null());

    EXPECT_THAT(keybinds[2]["action"], Eq("terminal"));
    EXPECT_TRUE(keybinds[2]["command"].is_null());
    EXPECT_THAT(keybinds[2]["xkb_keysym_name"], Eq("Return"));

    // The resolved modifiers are what the user physically holds; the configured
    // ones are what the config file said. Getting these backwards would emit
    // ["primary"] with the real meta bit missing.
    for (auto const& keybind : keybinds)
    {
        EXPECT_FALSE(keybind.contains("source"));
        EXPECT_THAT(keybind["modifiers"], Eq(nlohmann::json::array({ "meta" })));
        EXPECT_THAT(keybind["modifier_mask"], Eq(mir_input_event_modifier_meta));
        EXPECT_THAT(keybind["configured_modifiers"], Eq(nlohmann::json::array({ "primary" })));
    }
}
