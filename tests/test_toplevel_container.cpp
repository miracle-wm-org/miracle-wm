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
#include "container_listener.h"
#include "freestyle_window_container.h"
#include "leaf_container.h"
#include "mock_configuration.h"
#include "mock_output.h"
#include "mock_parent_container.h"
#include "mock_session.h"
#include "mock_surface.h"
#include "mock_window_controller.h"
#include "mock_workspace.h"
#include "plugin_managed_container.h"
#include "window_specification_matchers.h"

#include <gmock/gmock.h>
#include <gtest/gtest.h>

using namespace miracle;
using namespace testing;

namespace
{
geom::Rectangle const output_area {
    { 0,    0    },
    { 1920, 1080 }
};
geom::Rectangle const window_area {
    { 100, 200 },
    { 400, 300 }
};
int const border_size = 4;

enum class ContainerType
{
    freestyle,
    plugin,
    leaf
};

struct ContainerTypeParam
{
    ContainerType type;
    std::string name;
    MirDepthLayer base_layer;
    std::optional<geom::Rectangle> restored_clip;
};

class FullscreenListener : public NullContainerListener
{
public:
    MOCK_METHOD(void, on_container_fullscreen, (Container const&), (override));
};
}

/// Behavior that every type of window that can be fullscreened has in common.
class ToplevelContainerTest : public TestWithParam<ContainerTypeParam>
{
public:
    ToplevelContainerTest() :
        window(miral::Application(session), surface)
    {
        ON_CALL(*workspace, get_output()).WillByDefault(Return(output));
        ON_CALL(*workspace, transform()).WillByDefault(Return(glm::mat4(1.f)));
        ON_CALL(*output, get_area()).WillByDefault(ReturnRef(output_area));
        ON_CALL(*output, get_transform()).WillByDefault(Return(glm::mat4(1.f)));
        ON_CALL(*config, get_border_config()).WillByDefault(ReturnRef(border_config));
        ON_CALL(*surface, top_left()).WillByDefault([this]
        { return area.top_left; });
        ON_CALL(*surface, window_size()).WillByDefault([this]
        { return area.size; });

        fake_window_controller();

        switch (GetParam().type)
        {
        case ContainerType::freestyle:
            container = std::make_shared<FreestyleWindowContainer>(
                window, window_controller, state, workspace, config, true);
            break;
        case ContainerType::plugin:
            container = std::make_shared<PluginManagedContainer>(
                1, window, window_controller, state, workspace, config);
            break;
        case ContainerType::leaf:
            container = std::make_shared<LeafContainer>(
                workspace, window_controller, window_area, config, parent, state);
            container->associate_to_window(window);
            break;
        }

        state->add(container);
        container->register_interest(listener);
    }

    void request(MirWindowState requested, bool hidden = false)
    {
        miral::WindowSpecification spec;
        spec.state() = requested;
        container->handle_modify(spec, hidden);
    }

    void expect_fullscreen() const
    {
        EXPECT_TRUE(container->is_fullscreen());
        EXPECT_EQ(layer, mir_depth_layer_above);
        EXPECT_EQ(area, output_area);
        EXPECT_EQ(clip, std::nullopt);
    }

    void expect_restored() const
    {
        EXPECT_EQ(window_state, mir_window_state_restored);
        EXPECT_EQ(layer, GetParam().base_layer);
        EXPECT_EQ(area, window_area);
        EXPECT_EQ(clip, GetParam().restored_clip);
    }

    void expect_margins(int size)
    {
        EXPECT_CALL(*surface, set_window_margins(geom::DeltaY { size }, geom::DeltaX { size }, geom::DeltaY { size }, geom::DeltaX { size }));
    }

    /// Tracks what the container does to its window.
    void fake_window_controller()
    {
        ON_CALL(*window_controller, get_state(_)).WillByDefault([this](auto const&)
        { return window_state; });
        ON_CALL(*window_controller, modify(_, _)).WillByDefault([this](auto const&, miral::WindowSpecification const& spec)
        {
            if (spec.state())
            {
                window_state = spec.state().value();
                if (window_state == mir_window_state_fullscreen)
                    area = output_area;
            }
            if (spec.depth_layer())
                layer = spec.depth_layer().value();
            if (spec.top_left())
                area.top_left = spec.top_left().value();
            if (spec.size())
                area.size = spec.size().value();
        });
        ON_CALL(*window_controller, set_rectangle(_, _, _, _)).WillByDefault([this](auto const&, auto const&, geom::Rectangle const& to, bool)
        {
            area = to;
            clip = to;
        });
        ON_CALL(*window_controller, clip(_, _)).WillByDefault([this](auto const&, geom::Rectangle const& rect)
        { clip = rect; });
        ON_CALL(*window_controller, noclip(_)).WillByDefault([this](auto const&)
        { clip.reset(); });
        ON_CALL(*window_controller, hide(_)).WillByDefault([this](auto const&)
        {
            return RestoreResult { std::exchange(window_state, mir_window_state_hidden) };
        });
        ON_CALL(*window_controller, show(_, _)).WillByDefault([this](auto const&, RestoreResult const& result)
        {
            window_state = result.state == mir_window_state_hidden ? mir_window_state_restored : result.state;
            if (window_state == mir_window_state_fullscreen)
                area = output_area;
        });
    }

    MirWindowState window_state = mir_window_state_restored;
    MirDepthLayer layer = GetParam().base_layer;
    geom::Rectangle area = window_area;
    std::optional<geom::Rectangle> clip = window_area;

    BorderConfig border_config { .size = border_size };
    std::shared_ptr<CompositorState> state = std::make_shared<CompositorState>();
    std::shared_ptr<NiceMock<test::MockWindowController>> window_controller = std::make_shared<NiceMock<test::MockWindowController>>();
    std::shared_ptr<NiceMock<test::MockConfig>> config = std::make_shared<NiceMock<test::MockConfig>>();
    std::shared_ptr<NiceMock<test::MockWorkspace>> workspace = std::make_shared<NiceMock<test::MockWorkspace>>();
    std::shared_ptr<NiceMock<test::MockOutput>> output = std::make_shared<NiceMock<test::MockOutput>>();
    std::shared_ptr<NiceMock<test::MockParentContainer>> parent = std::make_shared<NiceMock<test::MockParentContainer>>();
    std::shared_ptr<NiceMock<test::MockSession>> session = std::make_shared<NiceMock<test::MockSession>>();
    std::shared_ptr<NiceMock<test::MockSurface>> surface = std::make_shared<NiceMock<test::MockSurface>>();
    std::shared_ptr<NiceMock<FullscreenListener>> listener = std::make_shared<NiceMock<FullscreenListener>>();
    miral::Window window;
    std::shared_ptr<ToplevelContainer> container;
};

TEST_P(ToplevelContainerTest, ClientEntersAndLeavesFullscreen)
{
    request(mir_window_state_fullscreen);
    expect_fullscreen();

    request(mir_window_state_restored);
    expect_restored();
}

TEST_P(ToplevelContainerTest, ToggleEntersAndLeavesFullscreen)
{
    EXPECT_TRUE(container->toggle_fullscreen());
    expect_fullscreen();

    EXPECT_TRUE(container->toggle_fullscreen());
    expect_restored();
}

TEST_P(ToplevelContainerTest, SettingTheStateEntersAndLeavesFullscreen)
{
    container->set_window_state(mir_window_state_fullscreen);
    expect_fullscreen();

    container->set_window_state(mir_window_state_restored);
    expect_restored();
}

TEST_P(ToplevelContainerTest, ToggleLeavesFullscreenThatClientEntered)
{
    request(mir_window_state_fullscreen);
    EXPECT_TRUE(container->toggle_fullscreen());
    expect_restored();
}

TEST_P(ToplevelContainerTest, ClientLeavesFullscreenThatToggleEntered)
{
    container->toggle_fullscreen();
    request(mir_window_state_restored);
    expect_restored();
}

TEST_P(ToplevelContainerTest, ExitFullscreenOnlyActsOnFullscreenWindows)
{
    EXPECT_FALSE(container->exit_fullscreen(false));

    container->toggle_fullscreen();
    EXPECT_TRUE(container->exit_fullscreen(false));
    expect_restored();
}

TEST_P(ToplevelContainerTest, StateLayerAndPlacementAreAppliedTogether)
{
    EXPECT_CALL(*window_controller, modify(_, _)).Times(0);
    EXPECT_CALL(*window_controller, modify(_, AllOf(test::has_state(mir_window_state_fullscreen), test::has_depth_layer(mir_depth_layer_above)))).Times(1);
    request(mir_window_state_fullscreen);
}

TEST_P(ToplevelContainerTest, ListenerIsNotifiedAfterClientChangesFullscreen)
{
    EXPECT_CALL(*listener, on_container_fullscreen(_)).WillOnce([this](auto const&)
    {
        EXPECT_TRUE(container->is_fullscreen());
    });
    request(mir_window_state_fullscreen);
    Mock::VerifyAndClearExpectations(listener.get());

    EXPECT_CALL(*listener, on_container_fullscreen(_)).WillOnce([this](auto const&)
    {
        EXPECT_FALSE(container->is_fullscreen());
    });
    request(mir_window_state_restored);
}

TEST_P(ToplevelContainerTest, ListenerIsNotifiedAfterToggle)
{
    EXPECT_CALL(*listener, on_container_fullscreen(_)).WillOnce([this](auto const&)
    {
        EXPECT_TRUE(container->is_fullscreen());
    });
    container->toggle_fullscreen();
}

TEST_P(ToplevelContainerTest, RepeatedFullscreenRequestDoesNotNotify)
{
    request(mir_window_state_fullscreen);
    EXPECT_CALL(*listener, on_container_fullscreen(_)).Times(0);
    request(mir_window_state_fullscreen);
    expect_fullscreen();
}

TEST_P(ToplevelContainerTest, BorderIsRemovedWhileFullscreen)
{
    expect_margins(0);
    request(mir_window_state_fullscreen);
    Mock::VerifyAndClearExpectations(surface.get());

    expect_margins(border_size);
    request(mir_window_state_restored);
}

TEST_P(ToplevelContainerTest, RestoredRequestDoesNotChangeLayer)
{
    // e.g. a window shown from the scratchpad
    layer = mir_depth_layer_above;
    request(mir_window_state_restored);
    EXPECT_EQ(layer, mir_depth_layer_above);
}

TEST_P(ToplevelContainerTest, FullscreenWindowStaysFullscreenWhenHiddenAndShown)
{
    request(mir_window_state_fullscreen);
    container->hide();

    // Mir requests the restored state when a client commits a buffer while hidden.
    request(mir_window_state_restored, true);
    EXPECT_EQ(window_state, mir_window_state_hidden);

    container->show();
    expect_fullscreen();
}

TEST_P(ToplevelContainerTest, FullscreenRequestedWhileHiddenIsAppliedWhenShown)
{
    container->hide();
    request(mir_window_state_fullscreen, true);
    EXPECT_EQ(window_state, mir_window_state_hidden);

    container->show();
    EXPECT_TRUE(container->is_fullscreen());
    EXPECT_EQ(layer, mir_depth_layer_above);
}

TEST_P(ToplevelContainerTest, ClientLeavesFullscreenWhileHidden)
{
    request(mir_window_state_fullscreen);
    container->hide();

    // Mir reports the state of a hidden window as hidden, whatever the client asked for.
    request(mir_window_state_hidden, true);
    EXPECT_EQ(window_state, mir_window_state_hidden);

    container->show();
    expect_restored();
}

INSTANTIATE_TEST_SUITE_P(
    AllWindowTypes,
    ToplevelContainerTest,
    Values(
        ContainerTypeParam { ContainerType::freestyle, "Freestyle", mir_depth_layer_always_on_top, std::nullopt },
        ContainerTypeParam { ContainerType::plugin, "Plugin", mir_depth_layer_application, std::nullopt },
        ContainerTypeParam { ContainerType::leaf, "Leaf", mir_depth_layer_application, window_area }),
    [](auto const& info)
{ return info.param.name; });
