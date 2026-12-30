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

#ifndef MIRACLE_TOPLEVEL_CONTAINER_H
#define MIRACLE_TOPLEVEL_CONTAINER_H

#include "window_container.h"
#include "window_controller.h"

#include <miral/window_specification.h>
#include <optional>

namespace miracle
{
class Config;

/// The base of every toplevel window container.
class ToplevelContainer : public WindowContainer
{
public:
    ToplevelContainer(
        uint64_t id,
        std::shared_ptr<RenderDataManager> const& rdm,
        std::shared_ptr<WindowController> const& window_controller,
        std::shared_ptr<Config> const& config);

    void show() override;
    void hide() override;
    void handle_modify(miral::WindowSpecification const&, bool hidden) override;
    bool toggle_fullscreen() override;
    bool exit_fullscreen(bool with_animations) override;
    bool is_fullscreen() const override;
    void set_window_state(MirWindowState state);

protected:
    /// The layer that the window lives on when it is not fullscreen.
    virtual MirDepthLayer base_depth_layer() const = 0;

    /// The state to use when the client requests \p requested.
    virtual MirWindowState resolve_state(MirWindowState requested) const = 0;

    virtual bool can_fullscreen() const = 0;

    /// The area to return to after fullscreen, or std::nullopt to not save one.
    virtual std::optional<geom::Rectangle> restorable_area() const = 0;

    /// Amend the geometry in \p mods as the window goes from \p current to \p next.
    virtual void adjust_geometry(
        miral::WindowSpecification& mods, MirWindowState current, MirWindowState next) const
        = 0;

    std::shared_ptr<Config> config;

private:
    void transition_to(MirWindowState next, miral::WindowSpecification mods, bool with_animations);
    void set_depth_layer(miral::WindowSpecification& mods, bool was_fullscreen, bool is_fullscreen) const;

    /// Set while the window is hidden.
    std::optional<RestoreResult> restore_result_;
    std::optional<geom::Rectangle> pre_fullscreen_area_;
    bool left_fullscreen_while_hidden_ = false;
};
}

#endif // MIRACLE_TOPLEVEL_CONTAINER_H
