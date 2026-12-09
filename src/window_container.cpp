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

#include "window_container.h"
#include "abstract_output.h"
#include "parent_container.h"
#include "render/render_data_manager.h"
#include "window_controller.h"

#include <glm/gtc/matrix_transform.hpp>

namespace
{
/// A transform that Mir's occlusion test refuses to cull through, but that no
/// shader can tell apart from the identity.
///
/// Every vertex miracle hands the GPU has `z == 0`, and the transform is
/// applied to the position before it becomes `gl_Position`, so scaling z scales
/// nothing at all. A translation in z would move the vertex within the clip
/// test, and anything touching the bottom-right element would introduce a
/// perspective divide that shrinks the surface - a z-scale is the only choice
/// that is inert for every transform it is composed with.
glm::mat4 const OCCLUSION_BYPASS = glm::scale(glm::mat4(1.f), glm::vec3(1.f, 1.f, 1.0001f));
}

miracle::WindowContainer::WindowContainer(
    uint64_t id,
    std::shared_ptr<RenderDataManager> const& rdm,
    std::shared_ptr<WindowController> const& window_controller,
    bool enable_render_data) :
    Container(id),
    rdm(rdm),
    window_controller_(window_controller),
    enable_render_data_(enable_render_data)
{
}

miracle::WindowContainer::~WindowContainer()
{
    if (render_id_.has_value())
        if (auto const locked = rdm.lock())
            locked->remove(render_id_.value());
}

void miracle::WindowContainer::associate_to_window(miral::Window const& window)
{
    window_ = window;
    last_applied_transform_.reset();
    last_applied_alpha_.reset();
    auto const workspace = get_workspace();
    auto const output = get_output();
    glm::mat4 workspace_transform(1.f);
    if (workspace)
        workspace_transform = workspace->transform();
    if (output)
        workspace_transform = output->get_transform() * workspace_transform;
    if (enable_render_data_)
    {
        if (auto const locked = rdm.lock())
        {
            render_id_ = locked->add({
                RenderData {
                            .window = window,
                            .needs_outline = needs_outline(),
                            .is_focused = is_focused(),
                            .transform = get_animation_transform(),
                            .workspace_transform = workspace_transform,
                            .output_area = get_output()->get_area() }
            });
        }
    }
}

void miracle::WindowContainer::update_output_area()
{
    auto const render_id = render_id_;
    if (!render_id.has_value())
        return;

    auto const output = get_output();
    if (!output)
        return;

    if (auto const locked = rdm.lock())
        locked->output_area_change(render_id.value(), output->get_area());
}

uint32_t miracle::WindowContainer::animation_handle() const
{
    return animation_handle_;
}

void miracle::WindowContainer::animation_handle(uint32_t handle)
{
    animation_handle_ = handle;
}

void miracle::WindowContainer::set_workspace_transform(glm::mat4 const& transform)
{
    workspace_effect.transform = transform;
    if (render_id_.has_value())
        if (auto const rdm_locked = rdm.lock())
            rdm_locked->workspace_transform_change(render_id_.value(), transform);
    rerender();
}

void miracle::WindowContainer::set_workspace_alpha(float a)
{
    workspace_effect.alpha = a;
    rerender();
}

glm::mat4 miracle::WindowContainer::get_window_transform() const
{
    return window_effect.transform;
}

float miracle::WindowContainer::get_window_alpha() const
{
    return window_effect.alpha;
}

void miracle::WindowContainer::set_window_transform(glm::mat4 const& t)
{
    window_effect.transform = t;
    if (render_id_.has_value())
    {
        if (auto const rdm_locked = rdm.lock())
        {
            auto const combined = window_effect.blend(animation_effect);
            rdm_locked->transform_change(render_id_.value(), combined.transform);
        }
    }
    rerender();
}

void miracle::WindowContainer::set_window_alpha(float alpha)
{
    window_effect.alpha = alpha;
    rerender();
}

void miracle::WindowContainer::set_window_shader_id(std::optional<uint8_t> shader_id)
{
    if (render_id_.has_value())
    {
        if (auto const rdm_locked = rdm.lock())
        {
            rdm_locked->shader_id_change(render_id_.value(), shader_id);
        }
    }
    // Nothing on the surface changed, but the compositor needs to redraw it
    // with the new shader.
    rerender(true);
}

void miracle::WindowContainer::set_window_geometry_shader_id(std::optional<uint8_t> geometry_shader_id)
{
    if (render_id_.has_value())
    {
        if (auto const rdm_locked = rdm.lock())
            rdm_locked->geometry_shader_id_change(render_id_.value(), geometry_shader_id);
    }
    request_redraw();
}

bool miracle::WindowContainer::set_window_shader_uniform(ShaderUniform const& uniform)
{
    if (render_id_.has_value())
    {
        if (auto const rdm_locked = rdm.lock())
        {
            if (!rdm_locked->shader_uniform_set(render_id_.value(), uniform))
                return false;
        }
    }
    request_redraw();
    return true;
}

void miracle::WindowContainer::clear_window_shader_uniform(std::optional<std::string> const& name)
{
    if (render_id_.has_value())
    {
        if (auto const rdm_locked = rdm.lock())
            rdm_locked->shader_uniform_clear(render_id_.value(), name);
    }
    request_redraw();
}

bool miracle::WindowContainer::can_animate()
{
    return true;
}

void miracle::WindowContainer::set_animation_transform(glm::mat4 transform)
{
    set_animation_effect(transform, std::nullopt, false);
}

glm::mat4 miracle::WindowContainer::get_workspace_transform() const
{
    return workspace_effect.transform;
}

void miracle::WindowContainer::set_animation_alpha(float a)
{
    set_animation_effect(std::nullopt, a, false);
}

void miracle::WindowContainer::set_animation_effect(
    std::optional<glm::mat4> const& transform,
    std::optional<float> alpha,
    bool force_redraw)
{
    if (transform)
    {
        animation_effect.transform = transform.value();
        if (render_id_.has_value())
        {
            if (auto const rdm_locked = rdm.lock())
            {
                auto const combined = window_effect.blend(animation_effect);
                rdm_locked->transform_change(render_id_.value(), combined.transform);
            }
        }
    }

    if (alpha)
        animation_effect.alpha = alpha.value();

    rerender(force_redraw);
}

glm::mat4 miracle::WindowContainer::get_animation_transform() const
{
    return animation_effect.transform;
}

void miracle::WindowContainer::set_animation_area(std::optional<geom::Rectangle> const& area)
{
    animation_area_ = area;
}

std::optional<geom::Rectangle> miracle::WindowContainer::animation_area() const
{
    return animation_area_;
}

bool miracle::WindowContainer::set_scale_content_to_clip(bool scale_content_to_clip)
{
    if (scale_content_to_clip_ == scale_content_to_clip)
        return false;

    scale_content_to_clip_ = scale_content_to_clip;
    if (render_id_.has_value())
    {
        if (auto const rdm_locked = rdm.lock())
            rdm_locked->scale_content_to_clip_change(render_id_.value(), scale_content_to_clip);
    }
    return true;
}

float miracle::WindowContainer::get_alpha() const
{
    return workspace_effect.alpha * window_effect.alpha * animation_effect.alpha;
}

void miracle::WindowContainer::on_focus_gained()
{
    if (auto sh_parent = get_parent().lock())
        sh_parent->on_focus_gained();
    if (render_id_.has_value())
        if (auto const rdm_locked = rdm.lock())
            rdm_locked->focus_change(render_id_.value(), true);
}

void miracle::WindowContainer::on_focus_lost()
{
    if (render_id_.has_value())
        if (auto const rdm_locked = rdm.lock())
            rdm_locked->focus_change(render_id_.value(), false);
}

void miracle::WindowContainer::set_occlusion_bypass(bool bypass)
{
    if (occlusion_bypass_ == bypass)
        return;

    occlusion_bypass_ = bypass;
    rerender();
}

glm::mat4 miracle::WindowContainer::occlusion_bypass_transform()
{
    return OCCLUSION_BYPASS;
}

void miracle::WindowContainer::request_redraw() const
{
    // Re-applying the current alpha notifies the surface observers
    // unconditionally, which marks the scene as damaged.
    if (auto const surface = window_.operator std::shared_ptr<mir::scene::Surface>())
        surface->set_alpha(surface->alpha());
}

void miracle::WindowContainer::rerender(bool force)
{
    if (force)
    {
        last_applied_transform_.reset();
        last_applied_alpha_.reset();
    }

    auto const w = window().value();
    if (auto const surface = w.operator std::shared_ptr<mir::scene::Surface>())
    {
        // Composed on the right so that it only changes how the input z - which
        // is always zero - contributes, whatever the composed transform is.
        auto const combined = workspace_effect.blend(window_effect.blend(animation_effect));
        auto const transform = occlusion_bypass_ ? combined.transform * OCCLUSION_BYPASS : combined.transform;

        // Exact comparison on purpose: a value that moved by a single ulp is
        // still a change the compositor should see.
        if (last_applied_transform_ != transform)
        {
            surface->set_transformation(transform);
            last_applied_transform_ = transform;
        }

        if (last_applied_alpha_ != combined.alpha)
        {
            surface->set_alpha(combined.alpha);
            last_applied_alpha_ = combined.alpha;
        }
    }
}

void miracle::WindowContainer::update_decorations(int border_size, bool fullscreen)
{
    bool const outlined = !fullscreen && needs_outline();
    int const margin = outlined ? border_size : 0;
    auto const w = window_;
    auto surface = w.operator std::shared_ptr<mir::scene::Surface>();
    surface->set_window_margins(
        mir::geometry::DeltaY { margin },
        mir::geometry::DeltaX { margin },
        mir::geometry::DeltaY { margin },
        mir::geometry::DeltaX { margin });

    if (render_id_.has_value())
        if (auto const locked = rdm.lock())
            locked->needs_outline_change(render_id_.value(), outlined);
}

bool miracle::WindowContainer::needs_outline() const
{
    return true;
}

void miracle::WindowContainer::on_open()
{
    if (window_controller_)
        window_controller_->open(window_);
}

bool miracle::WindowContainer::set_urgent(bool next)
{
    if (urgent_ == next)
        return false;

    urgent_ = next;
    return true;
}

bool miracle::WindowContainer::urgent() const
{
    return urgent_;
}
