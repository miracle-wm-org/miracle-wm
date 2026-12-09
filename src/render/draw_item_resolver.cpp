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

#define GLM_FORCE_RADIANS

#include "draw_item_resolver.h"
#include "blur_math.h"
#include "compositor_state.h"
#include "config.h"
#include "math_helpers.h"

#include <algorithm>
#include <glm/gtc/matrix_transform.hpp>
#include <mir/scene/surface.h>

namespace mg = mir::graphics;
namespace ms = mir::scene;
namespace mgl = mir::gl;
namespace geom = mir::geometry;
using namespace miracle;

namespace
{
/// Handed to windows that have no uniforms of their own.
std::vector<ShaderUniform> const no_uniforms;

glm::vec2 to_vec2(geom::Point const& point)
{
    return { static_cast<float>(point.x.as_int()), static_cast<float>(point.y.as_int()) };
}

glm::vec2 to_vec2(geom::Size const& size)
{
    return { static_cast<float>(size.width.as_int()), static_cast<float>(size.height.as_int()) };
}

bool is_empty(geom::Rectangle const& rect)
{
    return rect.size.width.as_int() <= 0 || rect.size.height.as_int() <= 0;
}

/// The window content within a stream drawn at \p stream_rect. A client that
/// draws its own shadows offsets its stream by a negative \p displacement, and
/// the shadows are assumed to extend as far on the far edges as the near ones.
mgl::RectF content_within_stream(mgl::RectF const& stream_rect, geom::Displacement const& displacement)
{
    float const inset_x = static_cast<float>(std::max(-displacement.dx.as_int(), 0));
    float const inset_y = static_cast<float>(std::max(-displacement.dy.as_int(), 0));
    mgl::RectF content {
        stream_rect.x + inset_x,
        stream_rect.y + inset_y,
        stream_rect.width - 2.f * inset_x,
        stream_rect.height - 2.f * inset_y
    };
    if (content.width <= 0.f || content.height <= 0.f)
        return stream_rect;
    return content;
}
}

DrawItemResolver::DrawItemResolver(
    std::shared_ptr<Config> const& config,
    std::shared_ptr<CompositorState> const& compositor_state) :
    config { config },
    compositor_state { compositor_state }
{
}

void DrawItemResolver::resolve(
    mg::RenderableList const& renderables,
    geom::Rectangle const& viewport,
    std::vector<DrawItem>& out)
{
    compositor_state->render_data_manager()->copy_if_changed(render_data_generation, render_data_cache);
    compositor_state->render_data_manager()->copy_blurred_shell_windows_if_changed(
        blurred_shell_generation, blurred_shell_cache);
    blur_enabled = config->blur().enabled;

    // Resolving the override once pins it for the whole frame, so a concurrent
    // release on another thread cannot destroy it while it is being asked for
    // placements.
    auto const scene_override = compositor_state->scene_override_manager()->try_resolve();

    Group group;
    bool first_renderable = true;
    for (size_t index = 0; index < renderables.size(); ++index)
    {
        auto const& renderable = renderables[index];
        ms::Surface const* surface = nullptr;
        if (auto const s = renderable->surface_if_any())
            surface = s.value();

        bool const new_group = first_renderable || surface != group.surface;
        first_renderable = false;
        if (new_group)
        {
            group = Group {};
            group.surface = surface;
            group.data = find_render_data(surface);
            group.blurs_content = group.data || is_blurred_shell_surface(surface);
            group_placements.clear();

            // The renderable only holds a raw, non-owning surface pointer, so the
            // surface may already be destroyed on the window management thread.
            // Only read live geometry through a pinned surface; otherwise fall
            // back to the renderable's own snapshot.
            auto const pinned = group.data
                ? std::shared_ptr<ms::Surface>(group.data->window)
                : nullptr;
            group.window_rect = pinned
                ? geom::Rectangle { pinned->top_left(), pinned->window_size() }
                : renderable->screen_position();
            if (scene_override && surface)
            {
                group.real = geom::Rectangle { surface->top_left(), surface->window_size() };
                scene_override->place(*surface, group.real, group_placements);
            }

            // A scene override owns how the window is presented, so a resize is
            // only drawn specially without one.
            if (pinned && group_placements.empty()
                && (!group.data->output_area || group.data->output_area->overlaps(viewport)))
                group.resize = resolve_group_resize(renderables, index, *pinned, *group.data);

            // A geometry shader works relative to the area that the window is
            // drawn in, and the content and the border must agree on it.
            if (group.resize)
                group.window_rect = group.resize->window_rect;
        }

        if (group_placements.empty())
        {
            emit(*renderable, group, nullptr, new_group, viewport, out);
            add_opaque_cover(*renderable, group);
            continue;
        }

        // More than one placement means the override wants this surface cloned:
        // the same panel or wallpaper drawn once per workspace tile.
        for (auto const& placement : group_placements)
            emit(*renderable, group, &placement, new_group, viewport, out);
    }
}

RenderData const* DrawItemResolver::find_render_data(ms::Surface const* surface) const
{
    if (!surface)
        return nullptr;

    for (auto const& item : render_data_cache)
    {
        if (item.window.operator std::shared_ptr<ms::Surface>().get() == surface)
            return &item;
    }

    return nullptr;
}

bool DrawItemResolver::is_blurred_shell_surface(ms::Surface const* surface) const
{
    if (!surface)
        return false;

    for (auto const& window : blurred_shell_cache)
    {
        if (window.operator std::shared_ptr<ms::Surface>().get() == surface)
            return true;
    }

    return false;
}

std::optional<BlurItem> DrawItemResolver::resolve_blur(
    mg::Renderable const& renderable,
    Group const& group,
    SceneOverridePlacement const* placement,
    bool first_in_group,
    float alpha) const
{
    if (!blur_enabled || !blur::is_visible(alpha))
        return std::nullopt;

    // A window is blurred behind wherever it can be seen through: all of it
    // while it is drawn translucent...
    //
    // Only its first renderable is, as the rest of them (its subsurfaces) are
    // drawn over its own translucent content, which must not be blurred.
    if (blur::is_translucent(alpha))
        return first_in_group ? std::optional<BlurItem> { BlurItem {} } : std::nullopt;

    // ...and otherwise wherever its own content has an alpha channel and its
    // client has not declared it opaque. Windows, popups and shell components
    // are blurred this way, but not the cursor.
    if (!group.blurs_content || !renderable.shaped())
        return std::nullopt;

    // The opaque region describes the buffer where it is committed, which
    // says nothing about it while a resize stretches it.
    if (group.resize && !placement)
        return first_in_group ? std::optional<BlurItem> { BlurItem {} } : std::nullopt;

    // Every renderable of the surface is blurred behind, not only the first:
    // popups and menus are often drawn into subsurfaces over an empty or
    // transparent main surface. Where an earlier renderable of the same
    // surface is opaque, what is behind is the window's own content, which is
    // not blurred.
    auto opaque_region = renderable.opaque_region();
    if (!first_in_group && !placement && group.opaque_cover.size() > 0)
    {
        if (!opaque_region)
            opaque_region = mir::geometry::Rectangles {};
        for (auto const& rect : group.opaque_cover)
            opaque_region->add(rect);
    }

    return BlurItem { .opaque_region = std::move(opaque_region) };
}

void DrawItemResolver::add_opaque_cover(mg::Renderable const& renderable, Group& group) const
{
    if (!blur_enabled || !group.blurs_content || group.resize || blur::is_translucent(renderable.alpha()))
        return;

    if (!renderable.shaped())
    {
        auto const clip = renderable.clip_area();
        group.opaque_cover.add(clip
                ? intersection_of(renderable.screen_position(), *clip)
                : renderable.screen_position());
        return;
    }

    if (auto const opaque_region = renderable.opaque_region())
    {
        for (auto const& rect : *opaque_region)
            group.opaque_cover.add(rect);
    }
}

std::optional<DrawItemResolver::GroupResize> DrawItemResolver::resolve_group_resize(
    mg::RenderableList const& renderables,
    size_t first,
    ms::Surface const& surface,
    RenderData const& tracked)
{
    if (!tracked.scale_content_to_clip)
        return std::nullopt;

    // The animated area of the window is its clip area, which is the same for
    // every renderable of the surface.
    auto const window_rect = renderables[first]->clip_area();
    if (!window_rect || is_empty(*window_rect))
        return std::nullopt;

    // The main stream is taken to be the largest one: subsurfaces are rarely
    // as large as the window that holds them.
    mg::Renderable const* main = nullptr;
    for (size_t i = first; i < renderables.size(); ++i)
    {
        auto const& r = renderables[i];
        auto const s = r->surface_if_any();
        if (!s || s.value() != &surface)
            break;

        auto const area = [](mg::Renderable const& renderable)
        {
            auto const size = renderable.screen_position().size;
            return static_cast<long>(size.width.as_int()) * size.height.as_int();
        };
        if (!main || area(*r) > area(*main))
            main = r.get();
    }

    if (!main)
        return std::nullopt;

    geom::Displacement displacement;
    for (auto const& stream : surface.get_streams())
    {
        if (static_cast<mg::Renderable::ID>(stream.stream.get()) == main->id())
        {
            displacement = stream.displacement;
            break;
        }
    }

    // The window's content sits inside of its margins, which hold the border.
    auto const window_size = surface.window_size();
    auto const content_size = surface.content_size();
    float const margin_x = static_cast<float>(std::max(window_size.width.as_int() - content_size.width.as_int(), 0)) / 2.f;
    float const margin_y = static_cast<float>(std::max(window_size.height.as_int() - content_size.height.as_int(), 0)) / 2.f;
    auto const window_f = to_rect_f(window_rect.value());
    mgl::RectF const dst {
        window_f.x + margin_x,
        window_f.y + margin_y,
        std::max(window_f.width - 2.f * margin_x, 1.f),
        std::max(window_f.height - 2.f * margin_y, 1.f)
    };

    auto const src = content_within_stream(to_rect_f(main->screen_position()), displacement);
    if (src.width <= 0.f || src.height <= 0.f)
        return std::nullopt;

    return GroupResize {
        .src = src,
        .dst = dst,
        .window_rect = window_rect.value(),
    };
}

bool DrawItemResolver::is_placement_visible(
    SceneOverridePlacement const& placement,
    Group const& group,
    geom::Rectangle const& viewport)
{
    // The override may draw the surface far from its tracked output area, so
    // cull against where the placement actually lands: the real rectangle
    // moved to the placement position, then transformed about its center.
    glm::vec2 const size {
        static_cast<float>(std::max(group.real.size.width.as_value(), 1)),
        static_cast<float>(std::max(group.real.size.height.as_value(), 1))
    };
    glm::vec2 const center = placement.position + size / 2.f;
    glm::vec2 min = center, max = center;
    for (auto const& corner : {
             placement.position,
             glm::vec2 { placement.position.x + size.x, placement.position.y          },
             glm::vec2 { placement.position.x,          placement.position.y + size.y },
             placement.position + size
    })
    {
        glm::vec2 const transformed = glm::vec2(placement.transformation * glm::vec4(corner - center, 0.f, 1.f)) + center;
        min = glm::min(min, transformed);
        max = glm::max(max, transformed);
    }

    geom::Rectangle const placement_rect {
        geom::Point { static_cast<int>(min.x),         static_cast<int>(min.y)         },
        geom::Size { static_cast<int>(max.x - min.x), static_cast<int>(max.y - min.y) }
    };

    // The override may lay a placement out so that it runs off the edge of
    // the output it belongs to - a carousel hangs its neighbours past both
    // sides on purpose - and only the part inside that output is real. Cull
    // against that, so a placement never appears on the output next door;
    // whatever hangs off the edge is clipped by the framebuffer anyway.
    auto const visible = placement.clip
        ? geom::generic::intersection_of(placement_rect, *placement.clip)
        : placement_rect;
    return visible.overlaps(viewport);
}

void DrawItemResolver::emit(
    mg::Renderable const& renderable,
    Group const& group,
    SceneOverridePlacement const* placement,
    bool first_in_group,
    geom::Rectangle const& viewport,
    std::vector<DrawItem>& out) const
{
    auto const* const tracked = group.data;
    float alpha = renderable.alpha();

    // A placement applies whether or not the surface is tracked: panels and
    // wallpapers deliberately have no render data of their own, but an override
    // still needs to be able to relocate them.
    if (placement)
    {
        alpha *= placement->opacity;

        // A placement that has faded out entirely - the other levels of an
        // overview, say - costs nothing to skip.
        if (alpha <= 0.001f)
            return;

        if (!is_placement_visible(*placement, group, viewport))
            return;
    }
    else if (tracked && tracked->output_area && !tracked->output_area->overlaps(viewport))
        return;

    // An overridden surface is never clipped. The clip rectangle describes
    // where the window management policy wanted the window to sit, which is
    // not where the override is drawing it, and the override already
    // controls the size the surface appears at.
    auto const clip = placement ? std::nullopt : renderable.clip_area();

    // An empty clip area means nothing of the surface is visible.
    if (clip && is_empty(*clip))
        return;

    auto const& border_config = config->get_border_config();
    bool const needs_outline = tracked && tracked->needs_outline;
    auto const screen_position = renderable.screen_position();

    DrawItem item;
    item.renderable = &renderable;
    item.window.window_rect = group.window_rect;
    item.window.uniforms = tracked ? &tracked->shader_uniforms : &no_uniforms;
    item.window.alpha = alpha;
    if (tracked)
    {
        item.window.workspace_transform = tracked->workspace_transform;
        item.shader_id = tracked->shader_id;

        // An override draws the surface somewhere other than its window
        // rectangle, which is what a geometry shader's coordinates are
        // relative to, so the two cannot be combined.
        if (!placement)
            item.window.geometry_shader_id = tracked->geometry_shader_id;
    }

    item.clip = clip;
    item.corner_radius = needs_outline
        ? std::max(static_cast<float>(border_config.radius) - static_cast<float>(border_config.size), 0.f)
        : 0.f;

    // These renderable method names could be better (see LP: #1236224)
    if (renderable.shaped()) // Client is RGBA
        item.blend = BlendMode::premultiplied;
    else if (alpha == 1.0f) // RGBX and no window translucency
        item.blend = BlendMode::opaque;
    else // RGBX, but the window is translucent
        item.blend = BlendMode::constant_alpha;

    if (placement)
    {
        // The surface is drawn at its real size but relocated to the placement
        // position, with the placement's transformation applied about the
        // exact (unrounded) center of the relocated rectangle. The policy's
        // own transform is intentionally not composed in: the override owns
        // the window's presentation while active.
        glm::vec2 const real_size = glm::max(to_vec2(group.real.size), glm::vec2(1.f));
        glm::vec2 const offset = placement->position - to_vec2(group.real.top_left);
        item.pivot = placement->position + real_size / 2.f;
        item.transform = placement->transformation
            * glm::translate(glm::mat4(1.f), glm::vec3(offset, 0.f));
        item.shape_size = to_vec2(group.real.size);
    }
    else
    {
        // The pivot is the center of what is actually drawn, so it follows
        // the clip area whenever there is one.
        auto const pivot_rect = clip.value_or(screen_position);
        item.pivot = to_vec2(pivot_rect.top_left) + to_vec2(pivot_rect.size) / 2.f;
        item.transform = tracked ? tracked->transform : renderable.transformation();

        // 'shape_size' describes the whole of what is drawn, before clipping.
        // That is the size the surface is stretched to when it is being scaled.
        if (group.resize)
        {
            item.dest = map(to_rect_f(screen_position), group.resize->src, group.resize->dst);
            item.shape_size = { item.dest->width, item.dest->height };
        }
        else
            item.shape_size = to_vec2(screen_position.size);
    }

    item.blur = resolve_blur(renderable, group, placement, first_in_group, alpha);

    if (first_in_group && needs_outline && group.surface)
    {
        BorderItem border;
        if (placement)
        {
            // The border wraps the window at its real size, relocated to the
            // placement, and is scaled along with it by the placement's own
            // transformation.
            border.rect = geom::Rectangle {
                geom::Point { static_cast<int>(placement->position.x), static_cast<int>(placement->position.y) },
                group.real.size
            };
            border.transform = placement->transformation;
        }
        else
        {
            auto const surface_clip = group.surface->clip_area();
            border.rect = surface_clip
                ? *surface_clip
                : geom::Rectangle { group.surface->top_left(), group.surface->window_size() };
            border.transform = tracked->transform;
        }

        auto const& color = tracked->is_focused ? border_config.focus_color : border_config.color;
        border.color = glm::vec4(color.r, color.g, color.b, color.a);
        border.radius = static_cast<float>(border_config.radius);
        border.width = static_cast<float>(border_config.size);
        item.border = border;
    }

    out.push_back(std::move(item));
}
