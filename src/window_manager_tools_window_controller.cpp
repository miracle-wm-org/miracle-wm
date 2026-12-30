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

#define MIR_LOG_COMPONENT "window_manager_tools_tiling_interface"

#include "window_manager_tools_window_controller.h"
#include "animator.h"
#include "compositor_state.h"
#include "config.h"
#include "leaf_container.h"
#include "plugin_bridge.h"
#include "policy.h"
#include "window_container.h"
#include "window_helpers.h"
#include <mir/log.h>
#include <mir/scene/surface.h>
#include <mir/server_action_queue.h>

using namespace miracle;

namespace
{
auto create_window_animation_callback(std::weak_ptr<Container> const& container, WindowManagerToolsWindowController* controller, std::shared_ptr<mir::ServerActionQueue> const& action_queue)
{
    return [container_weak = container, controller, action_queue](
               AnimationFrameResult const& result)
    {
        // Note: We MUST invoke this under the lock, because the window could theoretically get
        // removed while it is animation.
        controller->invoke_under_lock([container_weak = container_weak, result = result, controller = controller]
        {
            if (auto const container = container_weak.lock())
                controller->process_animation(result, container);
        });
    };
}
}

WindowManagerToolsWindowController::WindowManagerToolsWindowController(
    miral::WindowManagerTools const& tools,
    std::shared_ptr<Animator> const& animator,
    std::shared_ptr<PluginManager> const& plugin_manager,
    std::shared_ptr<mir::ServerActionQueue> const& server_action_queue,
    std::shared_ptr<CompositorState> const& state,
    std::shared_ptr<Config> const& config,
    std::shared_ptr<WindowIdMap> const& window_id_map) :
    tools { tools },
    animator { animator },
    plugin_manager { plugin_manager },
    server_action_queue { server_action_queue },
    state { state },
    config { config },
    window_id_map { window_id_map }
{
}

void WindowManagerToolsWindowController::open(miral::Window const& window)
{
    auto container = get_window_container(window);
    if (!container)
    {
        mir::log_error("Cannot set rectangle of window that lacks container");
        return;
    }

    if (!container->can_animate())
    {
        container->set_animation_alpha(1.0f);
        return;
    }

    geom::Rectangle rect { window.top_left(), window.size() };
    if (!config->are_animations_enabled())
    {
        process_animation(AnimationFrameResult { true, rect, std::nullopt, 1.0f }, container);
        return;
    }

    miral::WindowInfo const& win_info = tools.info_for(window);
    uint64_t win_id = 0;
    for (auto const& [id, w] : *window_id_map)
        if (w == window)
        {
            win_id = id;
            break;
        }
    AnimationData anim_data { AnimateableEvent::window_open, rect, rect, 0, 1 };
    anim_data.window_info = from_window(win_info, win_id, container.get());
    anim_data.window_name = win_info.name();
    animator->append(Animation(
        container->animation_handle(),
        config->get_animation_definition(AnimateableEvent::window_open),
        std::move(anim_data),
        create_window_animation_callback(container, this, server_action_queue), plugin_manager));
}

void WindowManagerToolsWindowController::set_rectangle(
    miral::Window const& window, geom::Rectangle const& from, geom::Rectangle const& to, bool with_animations)
{
    auto container = get_window_container(window);
    if (!container)
    {
        mir::log_error("Cannot set rectangle of window that lacks container");
        return;
    }

    if (!container->can_animate())
        return;

    if (!config->are_animations_enabled() || !with_animations)
    {
        process_animation(
            AnimationFrameResult {
                true,
                to,
                glm::mat4(1.f),
                std::nullopt },
            container);
        return;
    }

    miral::WindowInfo const& win_info = tools.info_for(window);
    uint64_t win_id = 0;
    for (auto const& [id, w] : *window_id_map)
        if (w == window)
        {
            win_id = id;
            break;
        }
    AnimationData anim_data { AnimateableEvent::window_move, from, to, 1, 1 };
    anim_data.window_info = from_window(win_info, win_id, container.get());
    anim_data.window_name = win_info.name();
    animator->append(Animation(
        container->animation_handle(),
        config->get_animation_definition(AnimateableEvent::window_move),
        std::move(anim_data),
        create_window_animation_callback(container, this, server_action_queue), plugin_manager));
}

MirWindowState WindowManagerToolsWindowController::get_state(miral::Window const& window)
{
    auto& window_info = tools.info_for(window);
    return window_info.state();
}

void WindowManagerToolsWindowController::change_state(miral::Window const& window, MirWindowState state)
{
    auto const& window_info = tools.info_for(window);
    miral::WindowSpecification spec;
    spec.state() = state;
    tools.place_and_size_for_state(spec, window_info);
    tools.modify_window(window, spec);
}

void WindowManagerToolsWindowController::clip(miral::Window const& window, geom::Rectangle const& r)
{
    auto& window_info = tools.info_for(window);
    window_info.clip_area(r);
}

void WindowManagerToolsWindowController::noclip(miral::Window const& window)
{
    auto& window_info = tools.info_for(window);
    window_info.clip_area({});
}

void WindowManagerToolsWindowController::select_active_window(miral::Window const& window)
{
    // While locked, the lock screen's own surfaces still have to be able to take
    // the keyboard - they only map after the lock has begun - but nothing that
    // is hidden behind them may.
    if (state->mode() == WindowManagerMode::locked)
    {
        auto const surface = window.operator std::shared_ptr<mir::scene::Surface>();
        if (surface && surface->visible_on_lock_screen())
            tools.select_active_window(window);
        return;
    }

    // The carousel focuses whatever is centered when it is dismissed, so
    // [overview] selects just like [normal] does.
    if (state->mode() != WindowManagerMode::normal && state->mode() != WindowManagerMode::overview)
        return;

    tools.select_active_window(window);
}

std::shared_ptr<WindowContainer> WindowManagerToolsWindowController::get_window_container(miral::Window const& window)
{
    if (window == miral::Window {})
        return nullptr;

    auto& info = tools.info_for(window);
    if (info.userdata())
        return static_pointer_cast<WindowContainer>(info.userdata());

    if (info.parent())
        return get_window_container(info.parent());

    return nullptr;
}

void WindowManagerToolsWindowController::raise(miral::Window const& window)
{
    tools.raise_tree(window);
}

void WindowManagerToolsWindowController::send_to_back(miral::Window const& window)
{
    tools.send_tree_to_back(window);
}

void WindowManagerToolsWindowController::process_animation(
    AnimationFrameResult const& result,
    std::shared_ptr<Container> const& container)
{
    // TODO (hack): we really need to refactor the entire animation system. The issue
    //  here is that our current system relies on us enqueuing animation processing
    //  onto the main loop for animations. However, this may cause a situation where
    //  a window is deleted, but we still have an animation pending to it. When we
    //  try to modify that windows, things blow up on us. The solution here is temporary
    //  but the real solution is to refactor how we're doing animations so that it is
    //  less generic and makes more sense. The "hack" is the try/catch block
    try
    {
        auto const& rectangle = result.rectangle;

        if (!container->window())
            return;

        auto const window = container->window().value();
        if (!window)
            return;

        if (rectangle)
        {
            miral::WindowSpecification spec;
            spec.top_left() = rectangle->top_left;
            // TODO: Remove once a real fix is added upstream
            // Fixes: https://github.com/miracle-wm-org/miracle-wm/issues/489
            // Workaround for: https://github.com/canonical/mir/issues/4222
            auto& info = tools.info_for(window);
            auto const next_size = geom::Size {
                geom::Width(std::max(rectangle->size.width.as_int(), info.min_width().as_value())),
                geom::Height(std::max(rectangle->size.height.as_int(), info.min_height().as_value()))
            };

            // Optimization: only tell the window about the new size when the sizes differ.
            if (next_size != window.size())
                spec.size() = next_size;

            tools.modify_window(info, spec);
        }

        auto const previous_clip = tools.info_for(window).clip_area();
        auto const window_container = Container::as_window_container(container);
        bool scaling_changed = false;
        if (result.is_complete)
        {
            if (result.rectangle)
                clip(window, result.rectangle.value());
            if (window_container)
            {
                window_container->set_animation_area(std::nullopt);
                scaling_changed = window_container->set_scale_content_to_clip(false);
            }
        }
        else if (result.clip_area)
        {
            clip(window, result.clip_area.value());
            if (window_container)
            {
                window_container->set_animation_area(result.clip_area);
                scaling_changed = window_container->set_scale_content_to_clip(result.scales_content);
            }
        }
        else if (rectangle)
        {
            clip(window, rectangle.value());
            if (window_container)
            {
                window_container->set_animation_area(rectangle);
                scaling_changed = window_container->set_scale_content_to_clip(false);
            }
        }

        // Mir does not tell its observers about a clip change, so a frame that
        // only moves the clip would never be composited unless something else
        // on the surface is touched too.
        // The same goes for the renderer starting or stopping to scale the
        // window's content.
        bool const clip_changed = tools.info_for(window).clip_area() != previous_clip;
        container->set_animation_effect(result.transform, result.opacity, clip_changed || scaling_changed);
    }
    catch (std::out_of_range const&)
    {
    }
}

void WindowManagerToolsWindowController::set_user_data(
    miral::Window const& window, std::shared_ptr<void> const& data)
{
    miral::WindowSpecification spec;
    spec.userdata() = data;
    tools.modify_window(window, spec);
}

void WindowManagerToolsWindowController::modify(
    miral::Window const& window, miral::WindowSpecification const& spec)
{
    auto placed = spec;
    tools.place_and_size_for_state(placed, tools.info_for(window));
    tools.modify_window(window, placed);
}

miral::WindowInfo& WindowManagerToolsWindowController::info_for(miral::Window const& window)
{
    return tools.info_for(window);
}

miral::ApplicationInfo& WindowManagerToolsWindowController::info_for(miral::Application const& app)
{
    return tools.info_for(app);
}

miral::ApplicationInfo& WindowManagerToolsWindowController::app_info(miral::Window const& window)
{
    return tools.info_for(window.application());
}

void WindowManagerToolsWindowController::close(miral::Window const& window)
{
    tools.ask_client_to_close(window);
}

void WindowManagerToolsWindowController::move_cursor_to(float x, float y)
{
    tools.move_cursor_to(geom::PointF { x, y });
}

miral::Window WindowManagerToolsWindowController::window_at(float x, float y)
{
    return tools.window_at({ x, y });
}

void WindowManagerToolsWindowController::invoke_under_lock(std::function<void()> const& f)
{
    tools.invoke_under_lock(f);
}

RestoreResult WindowManagerToolsWindowController::hide(miral::Window const& window)
{
    RestoreResult result {
        .state = get_state(window)
    };
    if (result.state != mir_window_state_restored && result.state != mir_window_state_hidden)
        result.restore_rect = tools.info_for(window).restore_rect();

    move_to_offscreen_workspace(window);
    change_state(window, mir_window_state_hidden);
    return result;
}

void WindowManagerToolsWindowController::show(miral::Window const& window, RestoreResult const& result)
{
    move_to_onscreen_workspace(window);
    auto const restore_state = result.state == mir_window_state_hidden
        ? mir_window_state_restored
        : result.state;

    // Mir takes the restore area of a hidden window to be wherever that window
    // currently is. For a window that was fullscreen when it was hidden, that is
    // the whole output, so leaving fullscreen later on would go nowhere. Putting
    // the window back in its restore area while it is still hidden avoids this.
    if (result.restore_rect && restore_state != mir_window_state_restored)
    {
        miral::WindowSpecification spec;
        spec.top_left() = result.restore_rect->top_left;
        spec.size() = result.restore_rect->size;
        tools.modify_window(window, spec);
    }

    change_state(window, restore_state);
}

void WindowManagerToolsWindowController::move_to_offscreen_workspace(miral::Window const& window)
{
    if (!offscreen)
        offscreen = tools.create_workspace();

    if (onscreen)
        tools.remove_tree_from_workspace(window, onscreen);

    tools.add_tree_to_workspace(window, offscreen);
}

void WindowManagerToolsWindowController::move_to_onscreen_workspace(miral::Window const& window)
{
    if (!onscreen)
        onscreen = tools.create_workspace();

    if (offscreen)
        tools.remove_tree_from_workspace(window, offscreen);

    tools.add_tree_to_workspace(window, onscreen);
}
