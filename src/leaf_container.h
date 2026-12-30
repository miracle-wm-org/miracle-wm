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

#ifndef MIRACLEWM_LEAF_NODE_H
#define MIRACLEWM_LEAF_NODE_H

#include "layout_scheme.h"
#include "scratchpad_state.h"
#include "toplevel_container.h"

#include <miral/window.h>
#include <miral/window_manager_tools.h>
#include <optional>

#include "render/render_data_manager.h"

namespace geom = mir::geometry;

namespace miracle
{

class CompositorState;
class OutputManager;

/// A [LeafContainer] always contains a single window.
class LeafContainer : public ToplevelContainer
{
public:
    LeafContainer(
        std::shared_ptr<AbstractWorkspace> const& workspace,
        std::shared_ptr<WindowController> const& window_controller,
        geom::Rectangle area,
        std::shared_ptr<Config> const& config,
        std::shared_ptr<ParentContainer> const& parent,
        std::shared_ptr<CompositorState> const& state);

    [[nodiscard]] geom::Rectangle get_logical_area() const override;
    [[nodiscard]] geom::Rectangle get_visible_area() const override;
    void set_logical_area(geom::Rectangle const& target_rect, bool with_animations = true) override;
    std::weak_ptr<ParentContainer> get_parent() const override;
    void set_parent(std::shared_ptr<ParentContainer> const&) override;
    void set_state(MirWindowState state);
    bool is_floatable() const override { return true; }
    bool is_movable() const override { return true; }
    void constrain() override;
    size_t get_min_width() const override;
    size_t get_min_height() const override;
    void handle_ready() override;
    void handle_raise() override;
    void on_focus_gained() override;
    bool resize(Direction direction, int pixels) override;
    bool set_size(std::optional<int> const& width, std::optional<int> const& height) override;
    mir::geometry::Rectangle confirm_placement(
        MirWindowState, mir::geometry::Rectangle const&) override;
    void on_move_to(geom::Point const&) override;
    void on_resize(geom::Size const&) override { }
    void handle_request_move(MirInputEvent const* input_event) override;
    void request_horizontal_layout() override;
    void request_vertical_layout() override;
    void toggle_layout(bool cycle_thru_all) override;
    void commit_changes() override;
    void show() override;
    void hide() override;
    std::shared_ptr<AbstractWorkspace> get_workspace() const override;
    void set_workspace(std::shared_ptr<AbstractWorkspace> const&) override;
    std::shared_ptr<AbstractOutput> get_output() const override;
    bool is_focused() const override;
    bool select_next(Direction) override;
    bool pinned() const override;
    bool pinned(bool) override;
    bool move(Direction) override;
    bool move_by(Direction, int) override;
    bool move_by(float, float) override;
    bool move_to(Container& other) override;
    bool move_to(int, int, bool with_animations) override;
    bool toggle_tabbing() override;
    bool toggle_stacking() override;
    bool drag_start() override;
    void drag(int x, int y) override;
    bool drag_stop() override;
    bool set_layout(LayoutScheme) override;
    bool anchored() const override { return true; }
    ScratchpadState scratchpad_state() const override;
    void scratchpad_state(ScratchpadState) override;
    LayoutScheme get_layout() const override;
    bool matches(ContainerScope const&) const override;
    nlohmann::json to_json(bool is_workspace_visible) const override;

    static std::shared_ptr<LeafContainer> handle_select(
        Container& from,
        Direction direction);
    static MirDepthLayer get_depth_layer(bool is_fullscreen);

protected:
    MirDepthLayer base_depth_layer() const override;
    MirWindowState resolve_state(MirWindowState requested) const override;
    bool can_fullscreen() const override;
    std::optional<geom::Rectangle> restorable_area() const override;
    void adjust_geometry(
        miral::WindowSpecification& mods, MirWindowState current, MirWindowState next) const override;

private:
    std::shared_ptr<WindowController> window_controller;
    std::shared_ptr<CompositorState> state;

    std::weak_ptr<AbstractWorkspace> workspace_;
    geom::Rectangle logical_area_;
    std::optional<geom::Rectangle> next_logical_area_;
    bool next_with_animations_ = true;
    std::weak_ptr<ParentContainer> parent_;
    std::optional<MirWindowState> next_state_;
    bool is_dragging_ = false;
    geom::Point dragged_position_;

    // Cache for visible area calculation (mutable: requires mutation in const methods)
    mutable std::optional<geom::Rectangle> cached_visible_area;
    mutable bool visible_area_dirty = true;

    void invalidate_visible_area_cache();
    static void handle_layout_scheme(Container* container, LayoutScheme scheme);
};

} // miracle

#endif // MIRACLEWM_LEAF_NODE_H
