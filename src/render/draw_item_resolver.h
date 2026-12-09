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

#ifndef MIRACLE_WM_DRAW_ITEM_RESOLVER_H
#define MIRACLE_WM_DRAW_ITEM_RESOLVER_H

#include "draw_item.h"
#include "render_data_manager.h"
#include "scene_override.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <mir/graphics/renderable.h>
#include <optional>
#include <vector>

namespace mir::scene
{
class Surface;
}

namespace miracle
{
class Config;
class CompositorState;

/// Turns the renderables of a frame into [DrawItem]s.
///
/// This is where everything that the window manager knows about a surface is
/// folded into how it is drawn: its tracked [RenderData], the placements of an
/// active [SceneOverride], a resize that is being animated, and so on. It does
/// not touch GL.
class DrawItemResolver
{
public:
    DrawItemResolver(
        std::shared_ptr<Config> const& config,
        std::shared_ptr<CompositorState> const& compositor_state);

    /// Appends the items to draw for \p renderables to \p out, in draw order.
    /// Renderables that cannot be seen in the \p viewport produce no item.
    ///
    /// The items point into \p renderables and into the resolver, so they are
    /// only valid until either changes.
    void resolve(
        mir::graphics::RenderableList const& renderables,
        mir::geometry::Rectangle const& viewport,
        std::vector<DrawItem>& out);

private:
    /// How a window that is being resized is drawn in the current frame.
    struct GroupResize
    {
        /// The content of the window, in the coordinates of its committed buffers.
        mir::gl::RectF src;
        /// Where that content is drawn instead.
        mir::gl::RectF dst;
        /// The animated area of the window, border included.
        mir::geometry::Rectangle window_rect;
    };

    /// What the renderables of a single surface have in common. Renderables
    /// are guaranteed to be grouped on a per-surface basis, so this is worked
    /// out once per surface and reused for the renderables that follow.
    struct Group
    {
        mir::scene::Surface const* surface = nullptr;
        RenderData const* data = nullptr;
        /// The real screen position of the surface; only valid when there are placements.
        mir::geometry::Rectangle real;
        mir::geometry::Rectangle window_rect;
        std::optional<GroupResize> resize;
        /// Whether the backdrop is blurred wherever the content can be seen
        /// through, and not only when the window as a whole is translucent.
        bool blurs_content = false;
        /// The parts of the renderables of the group drawn so far that are
        /// opaque, which the renderables after them are not blurred behind.
        mir::geometry::Rectangles opaque_cover;
    };

    /// Finds the [RenderData] tracked for \p surface in [render_data_cache], if any.
    RenderData const* find_render_data(mir::scene::Surface const* surface) const;

    /// Whether \p surface is a shell component that is blurred behind as
    /// windows are. See [RenderDataManager::add_blurred_shell_window].
    bool is_blurred_shell_surface(mir::scene::Surface const* surface) const;

    /// Works out whether, and where, the backdrop of \p renderable is blurred.
    ///
    /// \returns std::nullopt when it is not
    std::optional<BlurItem> resolve_blur(
        mir::graphics::Renderable const& renderable,
        Group const& group,
        SceneOverridePlacement const* placement,
        bool first_in_group,
        float alpha) const;

    /// Adds the opaque parts of \p renderable to [Group::opaque_cover], so that
    /// the renderables of the same surface drawn over it are not blurred
    /// behind there.
    void add_opaque_cover(mir::graphics::Renderable const& renderable, Group& group) const;

    /// Works out how the surface group starting at \p renderables[first] is drawn
    /// while an animation is scaling its content.
    ///
    /// \returns std::nullopt when the group is drawn as normal
    static std::optional<GroupResize> resolve_group_resize(
        mir::graphics::RenderableList const& renderables,
        size_t first,
        mir::scene::Surface const& surface,
        RenderData const& tracked);

    /// Whether a \p placement of the \p group can be seen in the \p viewport.
    static bool is_placement_visible(
        SceneOverridePlacement const& placement,
        Group const& group,
        mir::geometry::Rectangle const& viewport);

    /// Appends the item for \p renderable, unless it cannot be seen.
    ///
    /// \param placement where the scene override wants it, or nullptr to draw
    ///        it where it really is
    /// \param first_in_group whether this is the first renderable of the
    ///        \p group, which is the one that carries the border
    void emit(
        mir::graphics::Renderable const& renderable,
        Group const& group,
        SceneOverridePlacement const* placement,
        bool first_in_group,
        mir::geometry::Rectangle const& viewport,
        std::vector<DrawItem>& out) const;

    std::shared_ptr<Config> const config;
    std::shared_ptr<CompositorState> const compositor_state;

    /// A copy of the shared render data, refreshed in [resolve] only when the
    /// manager's generation has advanced since the last frame.
    std::vector<RenderData> render_data_cache;
    uint64_t render_data_generation = 0;

    /// A copy of the shell components that are blurred behind, refreshed as
    /// [render_data_cache] is.
    std::vector<miral::Window> blurred_shell_cache;
    uint64_t blurred_shell_generation = 0;

    /// Read once per frame, so that every window in it is blurred alike.
    bool blur_enabled = false;

    /// Scratch buffer that [SceneOverride::place] fills, reused between frames
    /// so that asking for placements costs no allocation in the steady state.
    std::vector<SceneOverridePlacement> group_placements;
};
}

#endif // MIRACLE_WM_DRAW_ITEM_RESOLVER_H
