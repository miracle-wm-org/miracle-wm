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

#ifndef MIRACLE_WINDOW_CONTAINER_H
#define MIRACLE_WINDOW_CONTAINER_H

#include "container.h"
#include "container_effect.h"
#include "render/shader_uniform.h"
#include <atomic>
#include <optional>
#include <string>

namespace miracle
{
class WindowController;
class RenderDataManager;
struct RenderData;

/// An intermediate container class for containers that directly hold a window.
///
/// This class extends [Container] with methods that are meaningful only for
/// containers that wrap an actual [miral::Window] (e.g. [LeafContainer],
/// [PluginManagedContainer], [ShellComponentContainer]).  [ParentContainer]
/// does not inherit from this class because it does not directly hold a window
/// and has no use for these methods.
class WindowContainer : public Container
{
public:
    WindowContainer(uint64_t id, std::shared_ptr<RenderDataManager> const& rdm, std::shared_ptr<WindowController> const& window_controller);
    ~WindowContainer() override;
    virtual void handle_ready() = 0;

    /// Handle a client-requested modification of this container's window.
    ///
    /// \param hidden true when this container's workspace is not currently
    ///        rendered (a background workspace or a hidden scratchpad). When
    ///        hidden, a requested window-state change must be deferred until the
    ///        container is next shown, so its workspace is not revealed
    ///        prematurely. Non-state modifications are still applied immediately.
    virtual void handle_modify(miral::WindowSpecification const&, bool hidden) = 0;
    virtual void handle_request_move(MirInputEvent const* input_event) = 0;
    virtual void on_open();
    virtual bool needs_outline() const;
    virtual void on_move_to(mir::geometry::Point const& top_left) = 0;
    virtual void on_resize(mir::geometry::Size const& size) = 0;
    virtual mir::geometry::Rectangle confirm_placement(
        MirWindowState, mir::geometry::Rectangle const&)
        = 0;

    virtual bool resize(Direction direction, int pixels) = 0;
    virtual bool toggle_fullscreen() = 0;
    /// Takes this container out of fullscreen, if it is fullscreen.
    /// @param with_animations false when the container is about to be grabbed by the
    ///        pointer, so that a restore animation does not fight the pointer.
    /// @returns true if the container left fullscreen
    virtual bool exit_fullscreen(bool with_animations);
    virtual bool select_next(Direction direction) = 0;
    virtual bool move(Direction direction) = 0;
    virtual bool move_by(Direction direction, int pixels) = 0;
    using Container::move_by; // un-hide Container::move_by(float, float)
    virtual bool move_to(Container& other) = 0;
    using Container::move_to; // un-hide Container::move_to(int, int, bool)
    virtual bool is_fullscreen() const = 0;
    /// Returns true if this container may be toggled between floating and tiled.
    virtual bool is_floatable() const = 0;
    /// Returns true if this container may be moved by the user with the pointer.
    virtual bool is_movable() const = 0;
    /// Returns true if this container may be resized by the user with the pointer.
    virtual bool is_resizable() const { return resizable_; }
    virtual bool drag_start() = 0;
    virtual bool drag_stop() = 0;
    virtual void drag(int x, int y) = 0;

    uint32_t animation_handle() const override;
    void animation_handle(uint32_t) override;
    void set_workspace_transform(glm::mat4 const& transform) override;
    void set_workspace_alpha(float a) override;
    glm::mat4 get_workspace_transform() const override;
    void set_animation_transform(glm::mat4 transform) override;
    void set_animation_alpha(float a) override;
    glm::mat4 get_animation_transform() const override;

    /// Set the area the animation system is currently drawing for this window.
    ///
    /// Set each frame while a rectangle animation is in flight and cleared
    /// (nullopt) when it completes. Lets operations issued mid-animation (e.g.
    /// repeated resizes) build on the on-screen size rather than the committed
    /// window size.
    void set_animation_area(std::optional<geom::Rectangle> const& area);
    [[nodiscard]] std::optional<geom::Rectangle> animation_area() const;

    /// Tell the renderer whether to scale this window's content to fit its
    /// animated clip area, which an animation asks for while it resizes the
    /// window (see AnimationFrameResult::scales_content).
    ///
    /// \returns true if the value changed, in which case the window must be
    ///          redrawn
    bool set_scale_content_to_clip(bool scale_content_to_clip);
    float get_alpha() const;
    void on_focus_gained() override;
    virtual void on_focus_lost();

    /// Associate this container with a \p window.
    ///
    /// \param window to associate
    void associate_to_window(miral::Window const& window);

    [[nodiscard]] std::optional<miral::Window> window() const override { return window_; }
    [[nodiscard]] bool has_render_data() const { return render_id_.has_value(); }

    /// Push this container's current output area into its render data.
    ///
    /// The renderer culls a window when its stored output area no longer
    /// overlaps the viewport, so this must be refreshed whenever the output's
    /// position or size changes (e.g. monitors are repositioned).
    void update_output_area();

    /// Get the window transform.
    glm::mat4 get_window_transform() const;

    /// Get the window-level alpha (does not include animation or workspace effects).
    float get_window_alpha() const;

    /// Set the transformation on the window.
    ///
    /// This transformation is applied before the animation transform.
    ///
    /// \param t
    virtual void set_window_transform(glm::mat4 const& t);

    /// Set the alpha of the window.
    ///
    /// This alpha is blended with both the animation and workspace alpha.
    ///
    /// \param alpha
    virtual void set_window_alpha(float alpha);
    virtual void set_window_shader_id(std::optional<uint8_t> shader_id);

    /// Set (or, with std::nullopt, clear) the per-window geometry shader.
    ///
    /// Safe to call from any thread: only the render data is touched, and the
    /// compositor is asked to redraw the surface.
    void set_window_geometry_shader_id(std::optional<uint8_t> geometry_shader_id);

    /// Set a plugin-owned uniform on every program that draws this window,
    /// replacing any uniform of the same name.
    ///
    /// Safe to call from any thread, like [set_window_geometry_shader_id].
    ///
    /// \returns false if the window already has [ShaderUniform::max_per_window] uniforms
    bool set_window_shader_uniform(ShaderUniform const& uniform);

    /// Clear the uniform called \p name, or every uniform if \p name is std::nullopt.
    ///
    /// Safe to call from any thread, like [set_window_geometry_shader_id].
    void clear_window_shader_uniform(std::optional<std::string> const& name);

    /// Retrieve the visible area of the container.
    ///
    /// This area may be different from the logical area and be used to clip it.
    ///
    /// \returns the visible area
    [[nodiscard]] virtual geom::Rectangle get_visible_area() const = 0;
    virtual bool matches(ContainerScope const&) const = 0;

    /// Check if animations are turned on for this type of window.
    virtual bool can_animate();

    /// Keep this container's window in the render list even when something
    /// else completely covers it.
    ///
    /// TODO: This is largely a hack for the wffects system.
    ///
    /// \param bypass whether to keep the window out of the occlusion cull
    void set_occlusion_bypass(bool bypass);

    /// Whether this container's window is opted out of occlusion culling.
    [[nodiscard]] bool occlusion_bypass() const { return occlusion_bypass_; }

    /// The visually inert matrix that [set_occlusion_bypass] composes in.
    [[nodiscard]] static glm::mat4 occlusion_bypass_transform();

    /// Change the urgency of the window.
    ///
    /// \param urgent new urgency
    /// \returns `true` if the urgency changed, otherwise `false`
    bool set_urgent(bool urgent);

    /// The urgency of the window.
    ///
    /// \returns the window's urgency
    bool urgent() const;

    void set_animation_effect(
        std::optional<glm::mat4> const& transform,
        std::optional<float> alpha,
        bool force_redraw) override;

protected:
    /// The render data that [associate_to_window] registers for \p window.
    virtual RenderData make_render_data(miral::Window const& window) const;

    /// Apply the border margins and outline for the window's fullscreen state.
    ///
    /// Fullscreen windows have neither margins nor an outline. This must be called
    /// on every fullscreen transition, whether it was requested by miracle or by
    /// the client (e.g. a browser fullscreening a video).
    ///
    /// \param border_size the configured border size
    /// \param fullscreen whether the window is fullscreen
    void update_decorations(int border_size, bool fullscreen);

    /// Push the combined workspace, window and animation effects to the surface.
    ///
    /// Each push fans out to every observer of the surface and wakes Mir's
    /// wayland and compositor threads, so values that have not changed since
    /// the last push are skipped.
    ///
    /// \param force push even if nothing changed, e.g. to make the compositor
    ///              redraw the surface for reasons the surface can't see
    void rerender(bool force = false);

    /// Marks the surface as damaged without touching any of the cached
    /// transform/alpha state, so it is safe off the window-manager thread.
    void request_redraw() const;
    std::weak_ptr<RenderDataManager> rdm;
    std::shared_ptr<WindowController> window_controller_;

    miral::Window window_;
    bool resizable_ = true;
    /// Plugins may change this at any time, including while the container is being moved.
    std::atomic<bool> movable_ = true;
    std::optional<uint32_t> render_id_;
    uint32_t animation_handle_;
    ContainerEffect workspace_effect;
    ContainerEffect window_effect;
    ContainerEffect animation_effect;
    std::optional<geom::Rectangle> animation_area_;

private:
    bool urgent_ = false;
    bool occlusion_bypass_ = false;
    bool scale_content_to_clip_ = false;
    std::optional<glm::mat4> last_applied_transform_;
    std::optional<float> last_applied_alpha_;
};

} // namespace miracle

#endif // MIRACLE_WINDOW_CONTAINER_H
