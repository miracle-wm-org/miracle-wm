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

#include "compositor_state.h"
#include "mock_command_controller.h"
#include "mock_configuration.h"
#include "mock_container.h"
#include "mock_output.h"
#include "mock_output_factory.h"
#include "output_manager.h"
#include "resize_service.h"
#include "stub_output_reassignment_scheduler.h"
#include "workspace_manager.h"
#include "workspace_observer.h"
#include <gmock/gmock.h>
#include <gtest/gtest.h>

using namespace miracle;
using namespace testing;

namespace
{
geom::Rectangle const default_area {
    { 100, 200 },
    { 400, 300 }
};
}

class ResizeServiceTest : public ::testing::Test
{
public:
    ResizeServiceTest() :
        command_controller(std::make_shared<NiceMock<test::MockCommandController>>()),
        service(command_controller, nullptr, nullptr, nullptr)
    {
    }

    std::shared_ptr<NiceMock<test::MockContainer>> make_floating(
        geom::Rectangle area = default_area)
    {
        auto container = std::make_shared<NiceMock<test::MockContainer>>();
        ON_CALL(*container, anchored()).WillByDefault(Return(false));
        ON_CALL(*container, get_logical_area()).WillByDefault(Return(area));
        ON_CALL(*container, get_min_width()).WillByDefault(Return(50));
        ON_CALL(*container, get_min_height()).WillByDefault(Return(50));
        return container;
    }

    std::shared_ptr<NiceMock<test::MockContainer>> make_tiled(
        geom::Rectangle area = default_area)
    {
        auto container = std::make_shared<NiceMock<test::MockContainer>>();
        ON_CALL(*container, anchored()).WillByDefault(Return(true));
        ON_CALL(*container, get_logical_area()).WillByDefault(Return(area));
        ON_CALL(*container, get_min_width()).WillByDefault(Return(50));
        ON_CALL(*container, get_min_height()).WillByDefault(Return(50));
        ON_CALL(*container, neighbor_north()).WillByDefault(Return(nullptr));
        ON_CALL(*container, neighbor_south()).WillByDefault(Return(nullptr));
        ON_CALL(*container, neighbor_east()).WillByDefault(Return(nullptr));
        ON_CALL(*container, neighbor_west()).WillByDefault(Return(nullptr));
        return container;
    }

    void start_resize(std::shared_ptr<WindowContainer> const& container,
        MirResizeEdge edge,
        float x = 200.f,
        float y = 300.f)
    {
        service.handle_request_resize(container, mir_pointer_action_button_down, edge, x, y);
    }

protected:
    std::shared_ptr<NiceMock<test::MockCommandController>> command_controller;
    ResizeService service;
};

// ---- Guard: not resizing ----

TEST_F(ResizeServiceTest, NotResizing_HandlePointerEvent_ReturnsFalse)
{
    EXPECT_FALSE(service.handle_pointer_event(100.f, 100.f, mir_pointer_action_motion, 0, 0));
}

// ---- handle_request_resize activation ----

TEST_F(ResizeServiceTest, HandleRequestResize_ButtonDown_StartsResizing)
{
    auto container = make_floating();
    EXPECT_CALL(*command_controller, set_mode(WindowManagerMode::resizing)).Times(1);

    service.handle_request_resize(container, mir_pointer_action_button_down, mir_resize_edge_east, 200.f, 300.f);

    EXPECT_TRUE(service.handle_pointer_event(210.f, 300.f, mir_pointer_action_motion, 0, 0));
}

TEST_F(ResizeServiceTest, HandleRequestResize_ButtonUp_DoesNotStartResizing)
{
    auto container = make_floating();
    EXPECT_CALL(*command_controller, set_mode(_)).Times(0);

    service.handle_request_resize(container, mir_pointer_action_button_up, mir_resize_edge_east, 200.f, 300.f);

    EXPECT_FALSE(service.handle_pointer_event(210.f, 300.f, mir_pointer_action_motion, 0, 0));
}

TEST_F(ResizeServiceTest, HandleRequestResize_SecondButtonDown_WhenAlreadyResizing_Ignored)
{
    auto container1 = make_floating();
    auto container2 = make_floating();

    EXPECT_CALL(*command_controller, set_mode(WindowManagerMode::resizing)).Times(1);

    service.handle_request_resize(container1, mir_pointer_action_button_down, mir_resize_edge_east, 200.f, 300.f);
    service.handle_request_resize(container2, mir_pointer_action_button_down, mir_resize_edge_west, 200.f, 300.f);
}

// ---- Stop behavior ----

TEST_F(ResizeServiceTest, HandlePointerEvent_ButtonUp_StopsResizingAndResetsMode)
{
    auto container = make_floating();
    start_resize(container, mir_resize_edge_east);

    EXPECT_CALL(*command_controller, set_mode(WindowManagerMode::normal)).Times(1);
    EXPECT_FALSE(service.handle_pointer_event(200.f, 300.f, mir_pointer_action_button_up, 0, 0));

    EXPECT_FALSE(service.handle_pointer_event(210.f, 300.f, mir_pointer_action_motion, 0, 0));
}

TEST_F(ResizeServiceTest, HandlePointerEvent_NonMotion_ReturnsFalse)
{
    auto container = make_floating();
    start_resize(container, mir_resize_edge_east);

    EXPECT_CALL(*container, set_logical_area(_, _)).Times(0);
    EXPECT_FALSE(service.handle_pointer_event(200.f, 300.f, mir_pointer_action_button_down, 0, 0));
}

TEST_F(ResizeServiceTest, HandlePointerEvent_MotionZeroDelta_ReturnsTrueNoResize)
{
    auto container = make_floating();
    start_resize(container, mir_resize_edge_east, 200.f, 300.f);

    EXPECT_CALL(*container, set_logical_area(_, _)).Times(0);
    EXPECT_TRUE(service.handle_pointer_event(200.f, 300.f, mir_pointer_action_motion, 0, 0));
}

// ---- Floating: cardinal edge motion ----

TEST_F(ResizeServiceTest, FloatingWindow_EastEdge_MotionRight_IncreasesWidth)
{
    auto container = make_floating();
    start_resize(container, mir_resize_edge_east, 200.f, 300.f);

    EXPECT_CALL(*container, set_logical_area(Truly([](geom::Rectangle const& r)
    {
        return r.top_left.x.as_int() == 100
            && r.top_left.y.as_int() == 200
            && r.size.width.as_int() == 410
            && r.size.height.as_int() == 300;
    }),
                                false))
        .Times(1);
    EXPECT_CALL(*container, commit_changes()).Times(1);

    EXPECT_TRUE(service.handle_pointer_event(210.f, 300.f, mir_pointer_action_motion, 0, 0));
}

TEST_F(ResizeServiceTest, FloatingWindow_WestEdge_MotionRight_DecreasesWidthMovesX)
{
    auto container = make_floating();
    start_resize(container, mir_resize_edge_west, 200.f, 300.f);

    EXPECT_CALL(*container, set_logical_area(Truly([](geom::Rectangle const& r)
    {
        return r.top_left.x.as_int() == 110
            && r.top_left.y.as_int() == 200
            && r.size.width.as_int() == 390
            && r.size.height.as_int() == 300;
    }),
                                false))
        .Times(1);

    EXPECT_TRUE(service.handle_pointer_event(210.f, 300.f, mir_pointer_action_motion, 0, 0));
}

TEST_F(ResizeServiceTest, FloatingWindow_SouthEdge_MotionDown_IncreasesHeight)
{
    auto container = make_floating();
    start_resize(container, mir_resize_edge_south, 200.f, 300.f);

    EXPECT_CALL(*container, set_logical_area(Truly([](geom::Rectangle const& r)
    {
        return r.top_left.x.as_int() == 100
            && r.top_left.y.as_int() == 200
            && r.size.width.as_int() == 400
            && r.size.height.as_int() == 315;
    }),
                                false))
        .Times(1);

    EXPECT_TRUE(service.handle_pointer_event(200.f, 315.f, mir_pointer_action_motion, 0, 0));
}

TEST_F(ResizeServiceTest, FloatingWindow_NorthEdge_MotionDown_DecreasesHeightMovesY)
{
    auto container = make_floating();
    start_resize(container, mir_resize_edge_north, 200.f, 300.f);

    EXPECT_CALL(*container, set_logical_area(Truly([](geom::Rectangle const& r)
    {
        return r.top_left.x.as_int() == 100
            && r.top_left.y.as_int() == 215
            && r.size.width.as_int() == 400
            && r.size.height.as_int() == 285;
    }),
                                false))
        .Times(1);

    EXPECT_TRUE(service.handle_pointer_event(200.f, 315.f, mir_pointer_action_motion, 0, 0));
}

// ---- Floating: minimum size clamping ----

TEST_F(ResizeServiceTest, FloatingWindow_EastEdge_MotionLeftBeyondMin_ClampsWidth)
{
    // width=60, min=50; dx=-15 would produce width 45, clamped to 50
    geom::Rectangle area {
        { 100, 200 },
        { 60,  300 }
    };
    auto container = make_floating(area);
    start_resize(container, mir_resize_edge_east, 200.f, 300.f);

    EXPECT_CALL(*container, set_logical_area(Truly([](geom::Rectangle const& r)
    {
        return r.top_left.x.as_int() == 100
            && r.size.width.as_int() == 50;
    }),
                                false))
        .Times(1);

    EXPECT_TRUE(service.handle_pointer_event(185.f, 300.f, mir_pointer_action_motion, 0, 0));
}

TEST_F(ResizeServiceTest, FloatingWindow_WestEdge_MotionRightBeyondMin_ClampsWidthAndResetsX)
{
    // width=60, min=50; dx=+15 would produce width 45, clamped to 50; pos.x must NOT be 115
    geom::Rectangle area {
        { 100, 200 },
        { 60,  300 }
    };
    auto container = make_floating(area);
    start_resize(container, mir_resize_edge_west, 200.f, 300.f);

    EXPECT_CALL(*container, set_logical_area(Truly([](geom::Rectangle const& r)
    {
        return r.top_left.x.as_int() == 100 // reset to original, not 115
            && r.size.width.as_int() == 50;
    }),
                                false))
        .Times(1);

    EXPECT_TRUE(service.handle_pointer_event(215.f, 300.f, mir_pointer_action_motion, 0, 0));
}

TEST_F(ResizeServiceTest, FloatingWindow_NorthEdge_MotionDownBeyondMin_ClampsHeightAndResetsY)
{
    // height=60, min=50; dy=+15 would produce height 45, clamped to 50; pos.y must NOT be 215
    geom::Rectangle area {
        { 100, 200 },
        { 400, 60  }
    };
    auto container = make_floating(area);
    start_resize(container, mir_resize_edge_north, 200.f, 300.f);

    EXPECT_CALL(*container, set_logical_area(Truly([](geom::Rectangle const& r)
    {
        return r.top_left.y.as_int() == 200 // reset to original, not 215
            && r.size.height.as_int() == 50;
    }),
                                false))
        .Times(1);

    EXPECT_TRUE(service.handle_pointer_event(200.f, 315.f, mir_pointer_action_motion, 0, 0));
}

// ---- Floating: drift prevention (multi-step motion) ----

TEST_F(ResizeServiceTest, FloatingWindow_WestEdge_MultipleMotions_AccumulatesWithoutDrift)
{
    // get_logical_area() always returns the original rect even after set_logical_area is called
    // (simulating a compositor that ignores position updates). The service must NOT re-read
    // from the container — it accumulates from its own cached values.
    auto container = make_floating(default_area);
    start_resize(container, mir_resize_edge_west, 200.f, 300.f);

    InSequence seq;
    // First motion: dx=10 → x: 100+10=110, width: 400-10=390
    EXPECT_CALL(*container, set_logical_area(Truly([](geom::Rectangle const& r)
    {
        return r.top_left.x.as_int() == 110
            && r.size.width.as_int() == 390;
    }),
                                false))
        .Times(1);
    // Second motion: dx=10 → x: 110+10=120, width: 390-10=380 (accumulated from first result)
    EXPECT_CALL(*container, set_logical_area(Truly([](geom::Rectangle const& r)
    {
        return r.top_left.x.as_int() == 120
            && r.size.width.as_int() == 380;
    }),
                                false))
        .Times(1);

    service.handle_pointer_event(210.f, 300.f, mir_pointer_action_motion, 0, 0);
    service.handle_pointer_event(220.f, 300.f, mir_pointer_action_motion, 0, 0);
}

// ---- Tiled window path ----

TEST_F(ResizeServiceTest, TiledWindow_MotionEvent_DoesNotCallSetLogicalAreaAndReturnsTrue)
{
    // With anchored()=true and all neighbors returning nullptr, execute_resize is a no-op.
    // set_logical_area must never be called on the tiled container.
    auto container = make_tiled();
    start_resize(container, mir_resize_edge_east, 200.f, 300.f);

    EXPECT_CALL(*container, set_logical_area(_, _)).Times(0);

    EXPECT_TRUE(service.handle_pointer_event(210.f, 300.f, mir_pointer_action_motion, 0, 0));
}

// ---- Pointer resize: begun by holding the modifiers and the secondary button ----

class PointerResizeTest : public ::testing::Test
{
public:
    PointerResizeTest() :
        output_manager(std::make_shared<OutputManager>(std::unique_ptr<test::MockOutputFactory>(output_factory), std::make_unique<test::StubOutputReassignmentScheduler>())),
        config(std::make_shared<NiceMock<test::MockConfig>>()),
        workspace_manager(std::make_shared<WorkspaceManager>(workspace_registry, config, output_manager)),
        command_controller(std::make_shared<NiceMock<test::MockCommandController>>()),
        service(command_controller, config, state, output_manager)
    {
        ON_CALL(*config, pointer_resize())
            .WillByDefault(Return(PointerResizeConfiguration {
                .enabled = true,
                .modifiers = mir_input_event_modifier_meta }));
        ON_CALL(*config, get_primary_button())
            .WillByDefault(Return(mir_pointer_button_primary));
        ON_CALL(*command_controller, set_mode(_))
            .WillByDefault(Invoke([this](WindowManagerMode mode)
        {
            state->mode(mode);
        }));

        ON_CALL(*output, get_workspaces())
            .WillByDefault(Return(std::vector<std::shared_ptr<AbstractWorkspace>> {}));
        EXPECT_CALL(*output_factory, create(_, _, _))
            .WillOnce(Return(std::shared_ptr<AbstractOutput>(output)));
        output_manager->create("Output1", 1, {
                                                 { 0,    0    },
                                                 { 1920, 1080 }
        },
            *workspace_manager);
    }

    /// Creates a container that is under the pointer wherever it is.
    std::shared_ptr<NiceMock<test::MockContainer>> make_floating_under_pointer(
        geom::Rectangle area = default_area)
    {
        auto container = std::make_shared<NiceMock<test::MockContainer>>();
        ON_CALL(*container, anchored()).WillByDefault(Return(false));
        ON_CALL(*container, get_logical_area()).WillByDefault(Return(area));
        ON_CALL(*container, get_min_width()).WillByDefault(Return(50));
        ON_CALL(*container, get_min_height()).WillByDefault(Return(50));
        ON_CALL(*output, intersect(_, _)).WillByDefault(Return(container));
        return container;
    }

    bool press(
        float x,
        float y,
        unsigned int modifiers = mir_input_event_modifier_meta,
        MirPointerButtons buttons = mir_pointer_button_secondary)
    {
        return service.handle_pointer_event(x, y, mir_pointer_action_button_down, modifiers, buttons);
    }

    bool move_to(float x, float y, MirPointerButtons buttons = mir_pointer_button_secondary)
    {
        return service.handle_pointer_event(x, y, mir_pointer_action_motion, mir_input_event_modifier_meta, buttons);
    }

    bool release(float x, float y, MirPointerButtons remaining_buttons = 0)
    {
        return service.handle_pointer_event(x, y, mir_pointer_action_button_up, mir_input_event_modifier_meta, remaining_buttons);
    }

    static auto area_is(int x, int y, int width, int height)
    {
        return Truly([=](geom::Rectangle const& r)
        {
            return r.top_left.x.as_int() == x
                && r.top_left.y.as_int() == y
                && r.size.width.as_int() == width
                && r.size.height.as_int() == height;
        });
    }

protected:
    test::MockOutputFactory* output_factory = new test::MockOutputFactory();
    NiceMock<test::MockOutput>* output = new NiceMock<test::MockOutput>();
    std::shared_ptr<OutputManager> output_manager;
    std::shared_ptr<NiceMock<test::MockConfig>> config;
    std::shared_ptr<WorkspaceObserverRegistrar> workspace_registry = std::make_shared<WorkspaceObserverRegistrar>();
    std::shared_ptr<WorkspaceManager> workspace_manager;
    std::shared_ptr<CompositorState> state = std::make_shared<CompositorState>();
    std::shared_ptr<NiceMock<test::MockCommandController>> command_controller;
    ResizeService service;
};

TEST_F(PointerResizeTest, PressWithModifiersAndSecondaryButton_SelectsContainerAndStartsResizing)
{
    auto container = make_floating_under_pointer();

    EXPECT_CALL(*command_controller, select_container(Eq(std::static_pointer_cast<Container>(container)))).Times(1);

    EXPECT_TRUE(press(450.f, 450.f));
    EXPECT_EQ(state->mode(), WindowManagerMode::resizing);
}

// default_area is { 100, 200 } with a size of { 400, 300 }, so its center is at { 300, 350 }.

TEST_F(PointerResizeTest, PressInSouthEastQuadrant_DragsSouthEastCorner)
{
    auto container = make_floating_under_pointer();
    ASSERT_TRUE(press(450.f, 450.f));

    EXPECT_CALL(*container, set_logical_area(area_is(100, 200, 410, 320), false)).Times(1);
    EXPECT_TRUE(move_to(460.f, 470.f));
}

TEST_F(PointerResizeTest, PressInSouthWestQuadrant_DragsSouthWestCorner)
{
    auto container = make_floating_under_pointer();
    ASSERT_TRUE(press(150.f, 450.f));

    EXPECT_CALL(*container, set_logical_area(area_is(90, 200, 410, 320), false)).Times(1);
    EXPECT_TRUE(move_to(140.f, 470.f));
}

TEST_F(PointerResizeTest, PressInNorthEastQuadrant_DragsNorthEastCorner)
{
    auto container = make_floating_under_pointer();
    ASSERT_TRUE(press(450.f, 250.f));

    EXPECT_CALL(*container, set_logical_area(area_is(100, 180, 410, 320), false)).Times(1);
    EXPECT_TRUE(move_to(460.f, 230.f));
}

TEST_F(PointerResizeTest, PressInNorthWestQuadrant_DragsNorthWestCorner)
{
    auto container = make_floating_under_pointer();
    ASSERT_TRUE(press(150.f, 250.f));

    EXPECT_CALL(*container, set_logical_area(area_is(90, 180, 410, 320), false)).Times(1);
    EXPECT_TRUE(move_to(140.f, 230.f));
}

TEST_F(PointerResizeTest, PressAtExactCenter_DragsSouthEastCorner)
{
    auto container = make_floating_under_pointer();
    ASSERT_TRUE(press(300.f, 350.f));

    EXPECT_CALL(*container, set_logical_area(area_is(100, 200, 410, 310), false)).Times(1);
    EXPECT_TRUE(move_to(310.f, 360.f));
}

TEST_F(PointerResizeTest, HorizontalMotion_OnlyChangesWidth)
{
    auto container = make_floating_under_pointer();
    ASSERT_TRUE(press(150.f, 250.f));

    EXPECT_CALL(*container, set_logical_area(area_is(90, 200, 410, 300), false)).Times(1);
    EXPECT_TRUE(move_to(140.f, 250.f));
}

TEST_F(PointerResizeTest, VerticalMotion_OnlyChangesHeight)
{
    auto container = make_floating_under_pointer();
    ASSERT_TRUE(press(150.f, 250.f));

    EXPECT_CALL(*container, set_logical_area(area_is(100, 180, 400, 320), false)).Times(1);
    EXPECT_TRUE(move_to(150.f, 230.f));
}

TEST_F(PointerResizeTest, TiledContainer_DiagonalDrag_ResizesAgainstBothNeighbors)
{
    auto container = std::make_shared<NiceMock<test::MockContainer>>();
    auto south = std::make_shared<NiceMock<test::MockContainer>>();
    auto east = std::make_shared<NiceMock<test::MockContainer>>();
    for (auto const& c : { container, south, east })
    {
        ON_CALL(*c, anchored()).WillByDefault(Return(true));
        ON_CALL(*c, get_min_width()).WillByDefault(Return(50));
        ON_CALL(*c, get_min_height()).WillByDefault(Return(50));
    }
    ON_CALL(*container, get_logical_area()).WillByDefault(Return(default_area));
    ON_CALL(*south, get_logical_area()).WillByDefault(Return(geom::Rectangle {
        { 100, 500 },
        { 400, 300 }
    }));
    ON_CALL(*east, get_logical_area()).WillByDefault(Return(geom::Rectangle {
        { 500, 200 },
        { 400, 300 }
    }));
    // Back-references are weak: returning `container` by value from the
    // neighbors' actions would form a shared_ptr cycle and leak the mocks.
    auto const container_lock = [weak = std::weak_ptr<Container>(container)]()
    {
        return weak.lock();
    };
    ON_CALL(*container, neighbor_south()).WillByDefault(Return(south));
    ON_CALL(*south, neighbor_north()).WillByDefault(container_lock);
    ON_CALL(*container, neighbor_east()).WillByDefault(Return(east));
    ON_CALL(*east, neighbor_west()).WillByDefault(container_lock);
    ON_CALL(*output, intersect(_, _)).WillByDefault(Return(container));

    ASSERT_TRUE(press(450.f, 450.f));

    // The south edge moves down by 20 and the east edge moves right by 10.
    EXPECT_CALL(*container, set_logical_area(area_is(100, 200, 400, 320), false)).Times(1);
    EXPECT_CALL(*south, set_logical_area(area_is(100, 520, 400, 280), false)).Times(1);
    EXPECT_CALL(*container, set_logical_area(area_is(100, 200, 410, 300), false)).Times(1);
    EXPECT_CALL(*east, set_logical_area(area_is(510, 200, 390, 300), false)).Times(1);
    EXPECT_TRUE(move_to(460.f, 470.f));
}

TEST_F(PointerResizeTest, PressWithoutModifiers_IsNotConsumed)
{
    make_floating_under_pointer();
    EXPECT_CALL(*command_controller, select_container(_)).Times(0);

    EXPECT_FALSE(press(450.f, 450.f, 0));
    EXPECT_EQ(state->mode(), WindowManagerMode::normal);
}

TEST_F(PointerResizeTest, PressWithAdditionalModifiers_IsNotConsumed)
{
    make_floating_under_pointer();

    EXPECT_FALSE(press(450.f, 450.f, mir_input_event_modifier_meta | mir_input_event_modifier_shift));
    EXPECT_EQ(state->mode(), WindowManagerMode::normal);
}

TEST_F(PointerResizeTest, PressWithPrimaryButton_IsNotConsumed)
{
    make_floating_under_pointer();

    EXPECT_FALSE(press(450.f, 450.f, mir_input_event_modifier_meta, mir_pointer_button_primary));
    EXPECT_EQ(state->mode(), WindowManagerMode::normal);
}

TEST_F(PointerResizeTest, PressWhileAnotherButtonIsHeld_IsNotConsumed)
{
    make_floating_under_pointer();

    EXPECT_FALSE(press(450.f, 450.f, mir_input_event_modifier_meta, mir_pointer_button_primary | mir_pointer_button_secondary));
    EXPECT_EQ(state->mode(), WindowManagerMode::normal);
}

TEST_F(PointerResizeTest, PrimaryButtonIsSecondary_ResizeIsOnThePrimaryButton)
{
    ON_CALL(*config, get_primary_button())
        .WillByDefault(Return(mir_pointer_button_secondary));
    make_floating_under_pointer();

    EXPECT_FALSE(press(450.f, 450.f, mir_input_event_modifier_meta, mir_pointer_button_secondary));
    EXPECT_TRUE(press(450.f, 450.f, mir_input_event_modifier_meta, mir_pointer_button_primary));
    EXPECT_EQ(state->mode(), WindowManagerMode::resizing);
}

TEST_F(PointerResizeTest, Disabled_PressIsNotConsumed)
{
    ON_CALL(*config, pointer_resize())
        .WillByDefault(Return(PointerResizeConfiguration {
            .enabled = false,
            .modifiers = mir_input_event_modifier_meta }));
    make_floating_under_pointer();

    EXPECT_FALSE(press(450.f, 450.f));
    EXPECT_EQ(state->mode(), WindowManagerMode::normal);
}

TEST_F(PointerResizeTest, NoContainerUnderPointer_PressIsNotConsumed)
{
    EXPECT_FALSE(press(450.f, 450.f));
    EXPECT_EQ(state->mode(), WindowManagerMode::normal);
}

TEST_F(PointerResizeTest, ContainerIsNotResizable_PressIsNotConsumed)
{
    auto container = make_floating_under_pointer();
    ON_CALL(*container, is_resizable()).WillByDefault(Return(false));

    EXPECT_FALSE(press(450.f, 450.f));
    EXPECT_EQ(state->mode(), WindowManagerMode::normal);
}

TEST_F(PointerResizeTest, ContainerCannotLeaveFullscreen_PressIsNotConsumed)
{
    auto container = make_floating_under_pointer();
    ON_CALL(*container, is_fullscreen()).WillByDefault(Return(true));
    ON_CALL(*container, exit_fullscreen(_)).WillByDefault(Return(false));

    EXPECT_FALSE(press(450.f, 450.f));
    EXPECT_EQ(state->mode(), WindowManagerMode::normal);
}

TEST_F(PointerResizeTest, ContainerIsFullscreen_LeavesFullscreenAndResizesFromRestoredArea)
{
    auto container = make_floating_under_pointer();

    // Fullscreen until exit_fullscreen is called, then back at its restored area.
    bool fullscreen = true;
    geom::Rectangle const fullscreen_area {
        { 0,    0    },
        { 1920, 1080 }
    };
    ON_CALL(*container, is_fullscreen()).WillByDefault([&]
    { return fullscreen; });
    ON_CALL(*container, get_logical_area())
        .WillByDefault([&]
    { return fullscreen ? fullscreen_area : default_area; });
    EXPECT_CALL(*container, exit_fullscreen(false)).WillOnce([&](bool)
    {
        fullscreen = false;
        return true;
    });

    // Grabbed 3/4 of the way across the fullscreen window, so the restored 400x300
    // window is placed with the cursor 3/4 of the way across it.
    EXPECT_CALL(*container, move_to(1140, 585, false)).Times(1);
    ASSERT_TRUE(press(1440.f, 810.f));
    EXPECT_EQ(state->mode(), WindowManagerMode::resizing);

    // The south-east corner is nearest to the cursor on the restored window.
    EXPECT_CALL(*container, set_logical_area(area_is(1140, 585, 410, 310), false)).Times(1);
    EXPECT_TRUE(move_to(1450.f, 820.f));
}

TEST_F(PointerResizeTest, NotInNormalMode_PressIsNotConsumed)
{
    make_floating_under_pointer();
    state->mode(WindowManagerMode::moving);

    EXPECT_FALSE(press(450.f, 450.f));
    EXPECT_EQ(state->mode(), WindowManagerMode::moving);
}

TEST_F(PointerResizeTest, Release_IsConsumedAndStopsResizing)
{
    auto container = make_floating_under_pointer();
    ASSERT_TRUE(press(450.f, 450.f));

    EXPECT_TRUE(release(450.f, 450.f));
    EXPECT_EQ(state->mode(), WindowManagerMode::normal);

    EXPECT_CALL(*container, set_logical_area(_, _)).Times(0);
    EXPECT_FALSE(move_to(460.f, 470.f, 0));
}

TEST_F(PointerResizeTest, ReleaseOfAnotherButton_IsConsumedAndResizeContinues)
{
    auto container = make_floating_under_pointer();
    ASSERT_TRUE(press(450.f, 450.f));

    EXPECT_TRUE(release(450.f, 450.f, mir_pointer_button_secondary));
    EXPECT_EQ(state->mode(), WindowManagerMode::resizing);

    EXPECT_CALL(*container, set_logical_area(area_is(100, 200, 410, 320), false)).Times(1);
    EXPECT_TRUE(move_to(460.f, 470.f));
}

TEST_F(PointerResizeTest, PressOfAnotherButtonWhileResizing_IsConsumed)
{
    make_floating_under_pointer();
    ASSERT_TRUE(press(450.f, 450.f));

    EXPECT_TRUE(press(450.f, 450.f, mir_input_event_modifier_meta, mir_pointer_button_primary | mir_pointer_button_secondary));
    EXPECT_EQ(state->mode(), WindowManagerMode::resizing);
}

TEST_F(PointerResizeTest, ContainerStopsBeingResizable_ResizeStops)
{
    auto container = make_floating_under_pointer();
    ASSERT_TRUE(press(450.f, 450.f));

    ON_CALL(*container, is_resizable()).WillByDefault(Return(false));
    EXPECT_CALL(*container, set_logical_area(_, _)).Times(0);
    EXPECT_FALSE(move_to(460.f, 470.f));
    EXPECT_EQ(state->mode(), WindowManagerMode::normal);
}

TEST_F(PointerResizeTest, DisabledWhileResizing_ResizeContinuesUntilRelease)
{
    auto container = make_floating_under_pointer();
    ASSERT_TRUE(press(450.f, 450.f));

    ON_CALL(*config, pointer_resize())
        .WillByDefault(Return(PointerResizeConfiguration { .enabled = false }));

    EXPECT_CALL(*container, set_logical_area(area_is(100, 200, 410, 320), false)).Times(1);
    EXPECT_TRUE(move_to(460.f, 470.f));
    EXPECT_TRUE(release(460.f, 470.f));
    EXPECT_EQ(state->mode(), WindowManagerMode::normal);
}

TEST_F(PointerResizeTest, ResizeRequestedByClient_ReleaseIsNotConsumed)
{
    auto container = make_floating_under_pointer();
    service.handle_request_resize(container, mir_pointer_action_button_down, mir_resize_edge_southeast, 450.f, 450.f);
    ASSERT_EQ(state->mode(), WindowManagerMode::resizing);

    EXPECT_FALSE(release(450.f, 450.f));
    EXPECT_EQ(state->mode(), WindowManagerMode::normal);
}
