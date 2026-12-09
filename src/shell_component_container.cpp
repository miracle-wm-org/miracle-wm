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

#include "shell_component_container.h"

#include "compositor_state.h"
#include "output_manager.h"
#include "render/render_data_manager.h"
#include "window_helpers.h"
#include "window_controller.h"
#include <mir/scene/session.h>
#include <mir/scene/surface.h>

#include "shell_application_manager.h"

namespace miracle
{

ShellComponentContainer::ShellComponentContainer(
    miral::Window const& window_,
    std::shared_ptr<WindowController> const& window_controller,
    std::shared_ptr<ShellApplicationDelegate>&& delegate,
    std::shared_ptr<OutputManager> const& output_manager,
    std::shared_ptr<CompositorState> const& compositor_state) :
    WindowContainer(compositor_state->next_container_id(), compositor_state->render_data_manager(), window_controller, false),
    window_controller { window_controller },
    delegate { std::move(delegate) },
    output_manager { output_manager },
    render_data_manager { compositor_state->render_data_manager() }
{
    associate_to_window(window_);
    update_blurred();
}

ShellComponentContainer::~ShellComponentContainer()
{
    if (!blurred)
        return;

    if (auto const manager = render_data_manager.lock())
        manager->remove_blurred_shell_window(window_);
}

void ShellComponentContainer::update_blurred()
{
    auto const manager = render_data_manager.lock();
    if (!manager || !window_)
        return;

    bool const should_blur = !window_helpers::is_background(window_controller->info_for(window_));
    if (should_blur == blurred)
        return;

    blurred = should_blur;
    if (blurred)
        manager->add_blurred_shell_window(window_);
    else
        manager->remove_blurred_shell_window(window_);
}

void ShellComponentContainer::show()
{
}

void ShellComponentContainer::hide()
{
}

void ShellComponentContainer::commit_changes()
{
}

mir::geometry::Rectangle ShellComponentContainer::get_logical_area() const
{
    return {
        window_.top_left(),
        window_.size()
    };
}

void ShellComponentContainer::set_logical_area(mir::geometry::Rectangle const& rectangle, bool with_animations)
{
    window_controller->set_rectangle(window_, get_visible_area(), rectangle, with_animations);
}

mir::geometry::Rectangle ShellComponentContainer::get_visible_area() const
{
    return get_logical_area();
}

void ShellComponentContainer::constrain()
{
}

std::weak_ptr<ParentContainer> ShellComponentContainer::get_parent() const
{
    return std::weak_ptr<ParentContainer>();
}

void ShellComponentContainer::set_parent(std::shared_ptr<ParentContainer> const& ptr)
{
}

size_t ShellComponentContainer::get_min_height() const
{
    return 0;
}

size_t ShellComponentContainer::get_min_width() const
{
    return 0;
}

void ShellComponentContainer::handle_ready()
{
    update_blurred();

    if (delegate)
        delegate->handle_ready(shared_from_this());
    else
        window_controller->select_active_window(window_);
}

void ShellComponentContainer::handle_modify(miral::WindowSpecification const& specification, bool /*hidden*/)
{
    // Shell components are output-level and are never on a hidden workspace, so there
    // is nothing to defer.
    window_controller->modify(window_, specification);
    update_blurred();
}

void ShellComponentContainer::handle_request_move(MirInputEvent const* input_event)
{
}

void ShellComponentContainer::handle_raise()
{
    window_controller->select_active_window(window_);
}

bool ShellComponentContainer::resize(Direction direction, int pixels)
{
    return false;
}

bool ShellComponentContainer::set_size(std::optional<int> const& width, std::optional<int> const& height)
{
    return false;
}

bool ShellComponentContainer::toggle_fullscreen()
{
    return false;
}

void ShellComponentContainer::request_horizontal_layout()
{
}

void ShellComponentContainer::request_vertical_layout()
{
}

void ShellComponentContainer::toggle_layout(bool)
{
}

void ShellComponentContainer::on_focus_gained()
{
    window_controller->raise(window_);
}

void ShellComponentContainer::on_move_to(mir::geometry::Point const& top_left)
{
}

void ShellComponentContainer::on_resize(mir::geometry::Size const&)
{
}

mir::geometry::Rectangle
ShellComponentContainer::confirm_placement(MirWindowState state, mir::geometry::Rectangle const& rectangle)
{
    return rectangle;
}

std::shared_ptr<AbstractWorkspace> ShellComponentContainer::get_workspace() const
{
    return nullptr;
}

std::shared_ptr<AbstractOutput> ShellComponentContainer::get_output() const
{
    auto const& info = window_controller->info_for(window_);
    if (info.has_output_id())
        return output_manager->from(info.output_id());
    return output_manager->focused();
}

glm::mat4 ShellComponentContainer::get_output_transform() const
{
    return glm::mat4(1.f);
}

bool ShellComponentContainer::is_focused() const
{
    return true;
}

bool ShellComponentContainer::select_next(miracle::Direction)
{
    return false;
}

bool ShellComponentContainer::pinned(bool)
{
    return false;
}

bool ShellComponentContainer::pinned() const
{
    return false;
}

bool ShellComponentContainer::move(Direction direction)
{
    return false;
}

bool ShellComponentContainer::move_by(Direction direction, int pixels)
{
    return false;
}

bool ShellComponentContainer::move_by(float dx, float dy)
{
    return false;
}

bool ShellComponentContainer::move_to(int x, int y, bool)
{
    miral::WindowSpecification spec;
    spec.top_left() = { x, y };
    window_controller->modify(window_, spec);
    return true;
}

bool ShellComponentContainer::is_fullscreen() const
{
    return false;
}

bool ShellComponentContainer::can_animate()
{
    return false;
}

nlohmann::json ShellComponentContainer::to_json(bool is_workspace_visible) const
{
    auto const app = window_.application();
    auto const& win_info = window_controller->info_for(window_);
    auto const visible_area = get_visible_area();
    auto const logical_area = get_logical_area();
    return {
        { "id",                   reinterpret_cast<std::uintptr_t>(this)                                                                                                                                                   },
        { "name",                 app->name()                                                                                                                                                                              },
        { "rect",                 {
                      { "x", logical_area.top_left.x.as_int() },
                      { "y", logical_area.top_left.y.as_int() },
                      { "width", logical_area.size.width.as_int() },
                      { "height", logical_area.size.height.as_int() },
                  }                                                                                                                                                                                       },
        { "focused",              is_focused()                                                                                                                                                                             },
        { "focus",                std::vector<int>()                                                                                                                                                                       },
        { "border",               "none"                                                                                                                                                                                   },
        { "current_border_width", 0                                                                                                                                                                                        },
        { "layout",               "dockarea"                                                                                                                                                                               },
        { "orientation",          "none"                                                                                                                                                                                   },
        { "window_rect",          {
                                                                                                                                                                                                     { "x", visible_area.top_left.x.as_int() },
                                                                                                                                                                                                     { "y", visible_area.top_left.y.as_int() },
                                                                                                                                                                                                     { "width", visible_area.size.width.as_int() },
                                                                                                                                                                                                     { "height", visible_area.size.height.as_int() },
                                                                                                                                                                                                 } },
        { "deco_rect",            {
                           { "x", 0 },
                           { "y", 0 },
                           { "width", logical_area.size.width.as_int() },
                           { "height", logical_area.size.height.as_int() },
                       }                                                                                                                                                                             },
        { "geometry",             {
                          { "x", 0 },
                          { "y", 0 },
                          { "width", logical_area.size.width.as_int() },
                          { "height", logical_area.size.height.as_int() },
                      }                                                                                                                                                                               },
        { "window",               0                                                                                                                                                                                        }, // TODO
        { "urgent",               urgent()                                                                                                                                                                                 },
        { "floating_nodes",       std::vector<int>()                                                                                                                                                                       },
        { "sticky",               false                                                                                                                                                                                    },
        { "type",                 "dockarea"                                                                                                                                                                               },
        { "fullscreen_mode",      is_fullscreen() ? 1 : 0                                                                                                                                                                  }, // TODO: Support value 2
        { "pid",                  app->process_id()                                                                                                                                                                        },
        { "app_id",               win_info.application_id()                                                                                                                                                                },
        { "visible",              true                                                                                                                                                                                     },
        { "shell",                "miracle-wm"                                                                                                                                                                             }, // TODO
        { "inhibit_idle",         false                                                                                                                                                                                    },
        { "idle_inhibitors",      {
                                                            { "application", "none" },
                                                            { "user", "visible" },
                                                        }                                                                                                                                      },
        { "window_properties",    nlohmann::json::object()                                                                                                                                                                 }, // TODO
        { "nodes",                std::vector<int>()                                                                                                                                                                       },
        { "window_properties",    nlohmann::json::object()                                                                                                                                                                 }
    };
}

} // miracle
