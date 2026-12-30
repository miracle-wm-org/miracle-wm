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

#include "toplevel_container.h"
#include "config.h"
#include "container_listener.h"
#include "window_helpers.h"

#include <utility>

using namespace miracle;

ToplevelContainer::ToplevelContainer(
    uint64_t id,
    std::shared_ptr<RenderDataManager> const& rdm,
    std::shared_ptr<WindowController> const& window_controller,
    std::shared_ptr<Config> const& config) :
    WindowContainer(id, rdm, window_controller),
    config { config }
{
}

void ToplevelContainer::show()
{
    auto const restore = std::exchange(restore_result_, std::nullopt);
    if (!restore)
        return;

    window_controller_->show(window_, restore.value());
    update_decorations(config->get_border_config().size, is_fullscreen());

    if (std::exchange(left_fullscreen_while_hidden_, false))
    {
        miral::WindowSpecification mods;
        if (auto const area = std::exchange(pre_fullscreen_area_, std::nullopt))
        {
            mods.top_left() = area->top_left;
            mods.size() = area->size;
        }
        adjust_geometry(mods, mir_window_state_fullscreen, window_controller_->get_state(window_));
        window_controller_->modify(window_, mods);
        constrain();
    }
}

void ToplevelContainer::hide()
{
    restore_result_ = window_controller_->hide(window_);
}

void ToplevelContainer::handle_modify(miral::WindowSpecification const& modifications, bool hidden)
{
    auto mods = modifications;
    if (mods.state())
    {
        auto const requested = mods.state().value();
        auto const resolved = resolve_state(requested);
        if (!hidden)
        {
            // Mir placed the window for the state that was refused.
            if (resolved != requested)
            {
                window_helpers::reset_optional(mods.top_left());
                window_helpers::reset_optional(mods.size());
            }

            transition_to(resolved, mods, false);
            return;
        }

        // Changing the state now would reveal the window, so wait until it is shown.
        auto const is_pending_fullscreen = [this]
        {
            return restore_result_ && restore_result_->state == mir_window_state_fullscreen;
        };
        bool const was_fullscreen = is_pending_fullscreen();
        window_helpers::defer_state(restore_result_, requested, resolved);
        window_helpers::reset_optional(mods.state());
        set_depth_layer(mods, was_fullscreen, is_pending_fullscreen());
        if (was_fullscreen != is_pending_fullscreen())
            left_fullscreen_while_hidden_ = was_fullscreen;
    }

    auto const current = window_controller_->get_state(window_);
    adjust_geometry(mods, current, current);
    window_controller_->modify(window_, mods);
}

bool ToplevelContainer::toggle_fullscreen()
{
    if (exit_fullscreen(true))
        return true;

    if (!can_fullscreen())
        return false;

    transition_to(mir_window_state_fullscreen, {}, true);
    return true;
}

bool ToplevelContainer::exit_fullscreen(bool with_animations)
{
    if (!is_fullscreen())
        return false;

    transition_to(mir_window_state_restored, {}, with_animations);
    return true;
}

bool ToplevelContainer::is_fullscreen() const
{
    return window_controller_->get_state(window_) == mir_window_state_fullscreen;
}

void ToplevelContainer::set_window_state(MirWindowState state)
{
    transition_to(state, {}, false);
}

void ToplevelContainer::transition_to(
    MirWindowState next, miral::WindowSpecification mods, bool with_animations)
{
    auto const current = window_controller_->get_state(window_);
    bool const was_fullscreen = current == mir_window_state_fullscreen;
    bool const will_be_fullscreen = next == mir_window_state_fullscreen;
    bool const fullscreen_changed = was_fullscreen != will_be_fullscreen;

    std::optional<geom::Rectangle> restore_area;
    if (fullscreen_changed)
    {
        auto const saved = std::exchange(pre_fullscreen_area_, std::nullopt);
        if (will_be_fullscreen && current == mir_window_state_restored)
            pre_fullscreen_area_ = restorable_area();
        else if (next == mir_window_state_restored)
            restore_area = saved;
    }

    mods.state() = next;
    set_depth_layer(mods, was_fullscreen, will_be_fullscreen);
    adjust_geometry(mods, current, next);
    window_controller_->modify(window_, mods);

    if (fullscreen_changed)
        update_decorations(config->get_border_config().size, will_be_fullscreen);

    if (restore_area)
        window_controller_->set_rectangle(window_, get_visible_area(), restore_area.value(), with_animations);

    // Animations leave a clip behind, so this has to come last.
    if (will_be_fullscreen)
        window_controller_->noclip(window_);
    else
        constrain();

    if (fullscreen_changed)
    {
        for_each_observer([this](ContainerListener* observer)
        {
            observer->on_container_fullscreen(*this);
        });
    }
}

void ToplevelContainer::set_depth_layer(
    miral::WindowSpecification& mods, bool was_fullscreen, bool is_fullscreen) const
{
    // Fullscreen windows share a layer with the panels in order to cover them.
    if (was_fullscreen != is_fullscreen)
        mods.depth_layer() = is_fullscreen ? mir_depth_layer_above : base_depth_layer();
}
