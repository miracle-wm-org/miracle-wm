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
#include "mock_session.h"
#include "mock_surface.h"
#include "mock_window_controller.h"
#include "render/render_data_manager.h"
#include "shell_application_spawner.h"
#include "shell_component_container.h"

#include <gmock/gmock.h>
#include <gtest/gtest.h>

using namespace miracle;
using namespace testing;

class ShellComponentContainerTest : public Test
{
public:
    ShellComponentContainerTest() :
        session(std::make_shared<NiceMock<test::MockSession>>()),
        surface(std::make_shared<NiceMock<test::MockSurface>>()),
        app(session),
        window(app, surface)
    {
    }

    /// The container is built without an output manager on purpose: shell
    /// components register their render data without asking for an output,
    /// which may not exist yet.
    std::shared_ptr<ShellComponentContainer> make_container()
    {
        return std::make_shared<ShellComponentContainer>(
            window, window_controller, nullptr, nullptr, state);
    }

    std::vector<RenderData> const& render_data()
    {
        state->render_data_manager()->copy_if_changed(generation, data);
        return data;
    }

protected:
    std::shared_ptr<CompositorState> state = std::make_shared<CompositorState>();
    std::shared_ptr<test::MockWindowController> window_controller = std::make_shared<NiceMock<test::MockWindowController>>();
    std::shared_ptr<NiceMock<test::MockSession>> session;
    std::shared_ptr<NiceMock<test::MockSurface>> surface;
    miral::Application app;
    miral::Window window;
    uint64_t generation = 0;
    std::vector<RenderData> data;
};

TEST_F(ShellComponentContainerTest, HasRenderData)
{
    auto const container = make_container();

    EXPECT_TRUE(container->has_render_data());
    ASSERT_EQ(render_data().size(), 1u);
    EXPECT_EQ(render_data()[0].window, window);
}

TEST_F(ShellComponentContainerTest, RenderDataLeavesTheComponentAsItsClientDrawsIt)
{
    auto const container = make_container();

    ASSERT_EQ(render_data().size(), 1u);
    auto const& tracked = render_data()[0];
    EXPECT_FALSE(tracked.needs_outline);
    EXPECT_EQ(tracked.transform, glm::mat4(1.f));
    EXPECT_EQ(tracked.workspace_transform, glm::mat4(1.f));
    EXPECT_FALSE(tracked.shader_id.has_value());
    EXPECT_FALSE(tracked.geometry_shader_id.has_value());
    EXPECT_FALSE(tracked.scale_content_to_clip);
}

TEST_F(ShellComponentContainerTest, RenderDataIsNeverCulledToAnOutput)
{
    auto const container = make_container();

    ASSERT_EQ(render_data().size(), 1u);
    EXPECT_FALSE(render_data()[0].output_area.has_value());
}

TEST_F(ShellComponentContainerTest, RenderDataIsRemovedWithTheContainer)
{
    auto container = make_container();
    ASSERT_EQ(render_data().size(), 1u);

    container.reset();
    EXPECT_TRUE(render_data().empty());
}

TEST_F(ShellComponentContainerTest, CannotAnimate)
{
    // DyingSurfaceManager relies on this to keep shell components out of the
    // close animation, now that they have render data.
    EXPECT_FALSE(make_container()->can_animate());
}
