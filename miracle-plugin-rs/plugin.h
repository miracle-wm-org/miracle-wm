/**
Copyright (C) 2024  Matthew Kosarek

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

#ifndef MIRACLE_WM_PLUGIN_H
#define MIRACLE_WM_PLUGIN_H

#include <mir_toolkit/common.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C"
{
#endif

#define MIRACLE_PLUGIN_VERSION 1

    /// A 2D point with integer coordinates.
    typedef struct
    {
        /// The x coordinate.
        int32_t x;

        /// The y coordinate.
        int32_t y;
    } miracle_point_t;

    /// A size with integer dimensions.
    typedef struct
    {
        /// The width.
        int32_t w;

        /// The height.
        int32_t h;
    } miracle_size_t;

    typedef enum
    {
        miracle_animation_type_window_open,

        miracle_animation_type_window_close,

        miracle_animation_type_window_move,

        miracle_animation_type_workspace_switch,

        miracle_animation_type_window_none
    } miracle_animation_type;

    /// Describes the properties of a window.
    ///
    /// Plugin authors may use this information to decide on the placement of a window.
    ///
    /// Use #miracle_plugin_get_application to get the application from which this window
    /// originated.
    ///
    /// Use #miracle_plugin_get_workspace to get the workspace of the window.
    typedef struct
    {
        /// The type of this window.
        enum MirWindowType window_type;

        /// The state of the window.
        enum MirWindowState state;

        /// The position of the window.
        ///
        /// If the window has not yet been placed, this will be arbitrary.
        miracle_point_t top_left;

        /// The size of the window.
        miracle_size_t size;

        /// The depth layer of the window.
        enum MirDepthLayer depth_layer;

        /// Pointer to internal data.
        ///
        /// Please do not use unless you plan to be very sneaky!
        uint64_t internal;

        /// The 4x4 transform matrix of the window (column-major).
        ///
        /// Defaults to the identity matrix.
        float transform[16];

        /// The alpha (opacity) of the window.
        ///
        /// Defaults to 1.0 (fully opaque).
        float alpha;
    } miracle_window_info_t;

    /// Describes a workspace.
    typedef struct
    {
        /// If `TRUE`, the workspace is valid.
        ///
        /// This may be `FALSE` for shell components that are not tethered to a particular
        /// workspace.
        int32_t is_set;

        /// If `TRUE`, #number is set.
        int32_t has_number;

        /// The number of the workspace.
        ///
        /// Only valid if #has_number is `TRUE`.
        uint32_t number;

        /// If `TRUE`, #name is set.
        int32_t has_name;

        /// Pointer to internal data.
        ///
        /// Please do not use unless you plan to be very sneaky.
        uint64_t internal;

        /// The position of the workspace area.
        miracle_point_t position;

        /// The size of the workspace area.
        miracle_size_t size;
    } miracle_workspace_t;

    typedef struct
    {
        /// If set to `TRUE`, the animation is considered completed.
        ///
        /// At this point, the animated object will be moved to its destination
        /// with the appropriate opacity. The animation will be removed from the
        /// system.
        int32_t completed;

        /// If `TRUE`, #area is set.
        int32_t has_area;

        /// The area as a packed rectangle of x, y, width, and height.
        ///
        /// Be careful when using this value, as Mir will set this as the _actual_
        /// rectangle of the object. For example, if setting a window's rectangle,
        /// Mir will issue a position and resize request to the window. This is
        /// NOT something that you would want to do every frame. It is better to use
        /// the #transform if you want to animate the scale.
        float area[4];

        /// If `TRUE`, #transform is set.
        int32_t has_transform;

        /// The transform to apply to the animated object.
        ///
        /// This transform is backed by a glm::mat4, which is a column-major transform.
        float transform[16];

        /// If `TRUE`, #opacity is set.
        int32_t has_opacity;

        /// The opacity of the object.
        ///
        /// This must be [0, 1].
        float opacity;

        /// If `TRUE`, #clip_area is set.
        ///
        /// When set, #clip_area is used as the scissor rectangle to reveal the
        /// window's surface gradually, while #area carries the window's actual
        /// target geometry sent to the client via configure. This separation
        /// avoids blank space during resize animations: the client renders at
        /// the final size immediately, and the clip progressively reveals it.
        int32_t has_clip_area;

        /// The scissor-clip rectangle as a packed x, y, width, height.
        float clip_area[4];
    } miracle_plugin_animation_frame_result_t;

    typedef struct
    {
        /// Animation type.
        ///
        /// This one of #miracle_animation_type.
        uint32_t type;

        /// The runtime of the animation frame in seconds.
        float runtime_seconds;

        /// The origin area, packed with x, y, w, and h.
        float origin[4];

        /// The destination area, packed with x, y, w, and h.
        float destination[4];

        /// The opacity start of the animation.
        float opacity_start;

        /// The opacity end of the animation.
        float opacity_end;

        /// If `TRUE`, #window_info and #window_name are valid.
        ///
        /// Set for window events (open, close, move). Not set for workspace events.
        int32_t has_window_info;

        /// Info about the window being animated.
        ///
        /// Only valid when #has_window_info is `TRUE`. The `internal` field is the
        /// stable window ID, usable for host calls such as #miracle_window_set_state.
        miracle_window_info_t window_info;

        /// Null-terminated window title (up to 255 characters).
        ///
        /// Only valid when #has_window_info is `TRUE`.
        char window_name[256];

        /// If `TRUE`, #workspace and #workspace_name are valid.
        int32_t has_workspace;

        /// Info about the workspace of the animated object.
        ///
        /// Only valid when #has_workspace is `TRUE`. The `internal` field is the
        /// stable workspace ID, usable for host calls such as
        /// #miracle_plugin_get_workspace_tree.
        miracle_workspace_t workspace;

        /// Null-terminated workspace name (up to 255 characters).
        ///
        /// Only valid when #has_workspace is `TRUE` and the workspace has a name.
        char workspace_name[256];

        /// If `TRUE`, #builtin is set.
        int32_t has_builtin;

        /// The frame that the configured built-in animation (e.g. `slide`) produces
        /// at #runtime_seconds.
        ///
        /// Returning this unchanged from `animate` delegates the frame to the
        /// built-in animation explicitly. It may also be modified first, e.g. to
        /// compose an extra transform on top of the built-in movement.
        miracle_plugin_animation_frame_result_t builtin;
    } miracle_plugin_animation_frame_data_t;

    /// Describes the properties of an application.
    ///
    /// Plugin authors may use #miracle_plugin_get_application to get the application
    /// given a window.
    typedef struct
    {
        /// The name of the application.
        const char* application_name;

        /// Internal data.
        uint64_t internal;
    } miracle_application_info_t;

    /// The type of the container.
    typedef enum miracle_container_type
    {
        /// The container has a single window in it.
        miracle_container_type_window,

        /// The container has multiple children in it.
        miracle_container_type_parent
    } miracle_container_type;

    /// Describes a layout for a container.
    typedef enum miracle_layout_scheme
    {
        /// None layout.
        miracle_layout_scheme_none,

        /// A horizontal layout.
        miracle_layout_scheme_horizontal,

        /// A vertical layout.
        miracle_layout_scheme_vertical,

        /// A tabbed layout.
        miracle_layout_scheme_tabbed,

        /// A stacked layout.
        miracle_layout_scheme_stacking
    } miracle_layout_scheme;

    /// Describes a container in a tree.
    ///
    /// A container may either a parent or a window. Parent containers
    /// have children, which can be retrieved via #miracle_plugin_get_child_from_container.
    ///
    /// The window of a window container can be retrieved via
    /// #miracle_plugin_get_window_info_from_container.
    typedef struct
    {
        /// The type of the container.
        ///
        /// This is a #miracle_container_type.
        uint32_t type;

        /// If `TRUE`, the container is floating within its workspace.
        ///
        /// This is only set if #type is #miracle_container_type_parent.
        int32_t is_floating;

        /// Describes how a container is laying out its content.
        ///
        /// This is #miracle_layut_scheme.
        ///
        /// This is only set if #type is #miracle_container_type_parent.
        uint32_t layout_scheme;

        /// The number of child containers inside of this container.
        ///
        /// Use #miracle_plugin_get_child_from_container to query the container by index.
        uint32_t num_child_containers;

        /// Pointer to internal data.
        ///
        /// Please do not use unless you plan to be very sneaky!
        uint64_t internal;
    } miracle_container_t;

    /// Describes an output.
    typedef struct
    {
        /// The position of the output.
        miracle_point_t position;

        /// The size of the output.
        miracle_size_t size;

        /// If `TRUE`, the output is the primary output, otherwise `FALSE`.
        int32_t is_primary;

        /// The number of workspaces on this output.
        uint32_t num_workspaces;

        /// Pointer to internal data.
        ///
        /// Please do not use unless you plan to be very sneaky.
        uint64_t internal;
    } miracle_output_t;

    /// Describes the placement strategy for a window.
    ///
    /// This is used by #miracle_placement_t.
    typedef enum miracle_window_management_strategy_t
    {
        /// If selected, the plugin lets miracle place the window according
        /// to its own strategy.
        miracle_window_management_strategy_system,

        /// Describes a window that will be placed in the tiling grid.
        miracle_window_management_strategy_tiled,

        /// Describes a window whose behavior is entirely determined by
        /// the plugin.
        miracle_window_management_strategy_freestyle
    } miracle_window_management_strategy_t;

    /// Describes a tiled placement which is controlled by the plugin system.
    typedef struct
    {
        /// The ID of the parent container that this window should be placed inside.
        ///
        /// If the container has #miracle_container_t::type of #miracle_container_type_window, then
        /// the #layout_scheme will be applied to that window to form a new
        /// parent before placing the window at the #index.
        ///
        /// If the container has #miracle_container_t::type of #miracle_container_type_parent, then
        /// the #layout_scheme will be ignored and the window will be placed at
        /// the #index.
        ///
        /// If this is 0, then it is assumed to be null.
        uint64_t parent_internal;

        /// The index at which this container will be placed within the parent.
        uint32_t index;

        /// The requested layout scheme of the new parent.
        ///
        /// This will only be used if #miracle_container_type_parent has #miracle_container_t::type of #miracle_container_type_parent.
        miracle_layout_scheme layout_scheme;
    } miracle_tiled_placement_t;

    /// Describes a freestyle placement which is fully controlled by the plugin.
    typedef struct
    {
        /// The top left position of the window.
        miracle_point_t top_left;

        /// The depth layer of the window.
        ///
        /// Plugin authors are encouraged to use #miracle_window_info_t::depth_layer
        /// unless they would like to force the window into a different depth for
        /// whatever reason.
        uint32_t depth_layer;

        /// The workspace that this window should be placed on.
        ///
        /// If `0`, the window will always be shown.
        ///
        /// Defaults to the currently selected workspace.
        uint64_t workspace_internal;

        /// The size of the window.
        ///
        /// This value may not be honored by the window itself.
        miracle_size_t size;

        /// The 4x4 transform matrix applied to the window (column-major).
        ///
        /// Defaults to the identity matrix.
        float transform[16];

        /// The alpha (opacity) of the window.
        ///
        /// Defaults to 1.0 (fully opaque).
        float alpha;

        /// Whether the window can be resized.
        ///
        /// Defaults to `TRUE`.
        int32_t resizable;

        /// Whether the window can be moved.
        ///
        /// Defaults to `TRUE`.
        int32_t movable;
    } miracle_freestyle_placement_t;

    typedef struct
    {
        /// The placement strategy for this window.
        ///
        /// This is miracle_window_management_strategy_t.
        ///
        /// Defaults to the #miracle_window_management_strategy_system.
        uint32_t strategy;

        /// The freestyle placement strategy.
        ///
        /// This is only honored if #strategy is #miracle_window_management_strategy_freestyle.
        miracle_freestyle_placement_t freestyle_placement;

        /// The titled placement strategy.
        ///
        /// This is only honored if #strategy is #miracle_window_management_strategy_tiled.
        miracle_tiled_placement_t tiled_placement;
    } miracle_placement_t;

    /// Describes a keyboard event.
    typedef struct
    {
        /// The keyboard action.
        uint32_t action;

        /// The keysym.
        uint32_t keysym;

        /// The raw scan code.
        int32_t scan_code;

        /// The modifiers held during the event.
        uint32_t modifiers;
    } miracle_keyboard_event_t;

    /// Describes a pointer event.
    typedef struct
    {
        /// The x position of the pointer.
        float x;

        /// The y position of the pointer.
        float y;

        /// The pointer action.
        ///
        /// This is one of the MirPointerAction values.
        uint32_t action;

        /// The modifiers held during the event.
        uint32_t modifiers;

        /// The buttons held during the event.
        uint32_t buttons;
    } miracle_pointer_event_t;

    /// Set the state of a plugin-managed window.
    ///
    /// \param window_internal the internal pointer from #miracle_window_info_t::internal
    /// \param state the new window state (a #MirWindowState value)
    /// \returns 0 on success, -1 on error
    int32_t miracle_window_set_state(int64_t window_internal, int32_t state);

    /// Move a plugin-managed window to a different workspace.
    ///
    /// \param window_internal the internal pointer from #miracle_window_info_t::internal
    /// \param workspace_internal the internal pointer from #miracle_workspace_t::internal
    /// \returns 0 on success, -1 on error
    int32_t miracle_window_set_workspace(int64_t window_internal, int64_t workspace_internal);

    /// Set the position and size of a plugin-managed window.
    ///
    /// \param window_internal the internal pointer from #miracle_window_info_t::internal
    /// \param x the new x position in pixels
    /// \param y the new y position in pixels
    /// \param width the new width in pixels
    /// \param height the new height in pixels
    /// \param animate non-zero to animate the transition, zero for immediate placement
    /// \returns 0 on success, -1 on error
    int32_t miracle_window_set_rectangle(int64_t window_internal, int32_t x, int32_t y, int32_t width, int32_t height, int32_t animate);

    /// Set the 4x4 column-major transform matrix of a plugin-managed window.
    ///
    /// \param window_internal the internal pointer from #miracle_window_info_t::internal
    /// \param transform pointer to 16 contiguous floats (column-major matrix)
    /// \returns 0 on success, -1 on error
    int32_t miracle_window_set_transform(int64_t window_internal, const float* transform);

    /// Set the alpha (opacity) of a plugin-managed window.
    ///
    /// \param window_internal the internal pointer from #miracle_window_info_t::internal
    /// \param alpha pointer to the new alpha value in [0, 1]
    /// \returns 0 on success, -1 on error
    int32_t miracle_window_set_alpha(int64_t window_internal, const float* alpha);

    /// Request that the compositor give keyboard focus to a plugin-managed window.
    ///
    /// \param window_internal the internal pointer from #miracle_window_info_t::internal
    /// \returns 0 on success, -1 on error
    int32_t miracle_window_request_focus(int64_t window_internal);

    /// Set the custom shader applied to a plugin-managed window.
    ///
    /// Pass the ID returned by #miracle_register_window_shader to activate
    /// the shader, or pass -1 to clear any custom shader and revert to default rendering.
    ///
    /// \param window_internal the internal pointer from #miracle_window_info_t::internal
    /// \param shader_id the shader ID returned by #miracle_register_window_shader, or -1 to clear
    /// \returns 0 on success, -1 on error
    int32_t miracle_window_set_shader_id(int64_t window_internal, int32_t shader_id);

    /// Set the geometry shader applied to a window.
    ///
    /// Pass the ID returned by #miracle_register_window_geometry_shader to activate
    /// the shader, or pass -1 to clear it and revert to the window's plain geometry.
    ///
    /// \param window_internal the internal pointer from #miracle_window_info_t::internal
    /// \param geometry_shader_id the ID from #miracle_register_window_geometry_shader, or -1 to clear
    /// \returns 0 on success, -1 on error
    int32_t miracle_window_set_geometry_shader_id(int64_t window_internal, int32_t geometry_shader_id);

    /// The GLSL type of a uniform set with #miracle_window_set_shader_uniform.
    typedef enum
    {
        /// `float`, read from 1 float.
        miracle_shader_uniform_type_float = 0,
        /// `vec2`, read from 2 floats.
        miracle_shader_uniform_type_vec2 = 1,
        /// `vec3`, read from 3 floats.
        miracle_shader_uniform_type_vec3 = 2,
        /// `vec4`, read from 4 floats.
        miracle_shader_uniform_type_vec4 = 3,
        /// `int`, read from 1 int32.
        miracle_shader_uniform_type_int = 4,
        /// `mat4`, read from 16 floats in column-major order.
        miracle_shader_uniform_type_mat4 = 5,
    } miracle_shader_uniform_type;

    /// Set the uniform called \p name on every shader that draws a window.
    ///
    /// The value is owned by the plugin. This is only really useful for when you
    /// are defining a custom shader (fragment, geometry, or otherwise), and need access
    /// to some special data while it runs. Shaders that do not declare \p name, or that
    /// declare it with a type other than \p type, ignore it.
    ///
    /// Setting a uniform replaces any previous value of the same name, and schedules a
    /// redraw of the window. A window may have at most 16 uniforms, and names may be at
    /// most 64 bytes long. Names that the compositor sets itself (e.g. `u_world_to_clip`,
    /// `u_alpha`) and those starting with `gl_` are rejected, as are uniform arrays.
    ///
    /// \param window_internal the internal pointer from #miracle_window_info_t::internal
    /// \param name pointer to the uniform's name bytes (not NUL-terminated)
    /// \param name_len byte length of \p name
    /// \param type a #miracle_shader_uniform_type
    /// \param value pointer to as many floats (or int32s) as \p type holds
    /// \returns 0 on success, -1 on error
    int32_t miracle_window_set_shader_uniform(
        int64_t window_internal, const char* name, int32_t name_len, uint32_t type, const void* value);

    /// Clear a uniform set with #miracle_window_set_shader_uniform.
    ///
    /// Shaders that read a cleared uniform see zero. Clearing schedules a redraw of the window.
    ///
    /// \param window_internal the internal pointer from #miracle_window_info_t::internal
    /// \param name pointer to the uniform's name bytes, or NULL to clear every uniform
    /// \param name_len byte length of \p name, or 0 to clear every uniform
    /// \returns 0 on success, -1 on error
    int32_t miracle_window_clear_shader_uniform(int64_t window_internal, const char* name, int32_t name_len);

    /// Queue a custom per-frame animation.
    ///
    /// The compositor will call the plugin's `custom_animate` WASM export each frame
    /// for `duration_seconds` seconds, then automatically remove the animation.
    /// The plugin is responsible for all visual side effects (e.g. calling
    /// #miracle_window_set_transform) from within that callback.
    ///
    /// \param plugin_handle    the handle returned to `init()` — use `miracle_get_plugin_handle()`
    /// \param out_animation_id pointer to receive the host-generated unique animation ID
    /// \param duration_seconds how long (in seconds) the animation should run before auto-removal
    /// \returns 0 on success, -1 on error
    int32_t miracle_queue_custom_animation(int32_t plugin_handle, int32_t* out_animation_id, float duration_seconds);

    /// Stop a custom animation before its duration elapses.
    ///
    /// \param plugin_handle the handle returned to `init()` — use `miracle_get_plugin_handle()`
    /// \param animation_id  the ID received from #miracle_queue_custom_animation
    /// \returns 0 on success, -1 if the animation is not running
    int32_t miracle_cancel_custom_animation(int32_t plugin_handle, int32_t animation_id);

    /// A single shader-pass descriptor used with #miracle_register_window_shader.
    typedef struct
    {
        /// Pointer to the GLSL source bytes for this pass.
        const char* glsl;

        /// Byte length of the GLSL source.
        int32_t len;
    } miracle_shader_pass_t;

    /// Register a multi-pass GLSL shader for use in window rendering.
    ///
    /// Each pass is a piece of GLSL ES 3.20 that defines `vec4 effect(vec2 uv)`,
    /// which returns the color at a texture coordinate. It never sees a sampler.
    /// Instead, the compositor provides:
    ///
    /// ```glsl
    /// vec4 src(vec2 uv);            // the output of the previous pass, or the original for the first pass
    /// vec4 original(vec2 uv);       // what is being drawn, untouched
    /// uniform vec2 u_size;          // the size of what is being drawn, in pixels
    /// uniform float u_time;         // seconds since the compositor started
    /// uniform float u_time_of_day;  // seconds since local midnight
    /// ```
    ///
    /// A pass must not have a `#version` line or a `main`.
    ///
    /// Passes are chained: pass *i* reads the output of pass *i-1* with `src`. The
    /// alpha, rounded corners and transform of the window are applied to what the
    /// last pass returns. It may also declare any uniforms set with
    /// #miracle_window_set_shader_uniform.
    ///
    /// \param plugin_handle the registering plugin's handle (from
    ///                      `miracle_get_plugin_handle()`); the host uses it to remove
    ///                      the shader when the plugin unloads
    /// \param passes     pointer to an array of #miracle_shader_pass_t descriptors
    /// \param num_passes number of elements in the array
    /// \returns unique uint8_t identifier (≥ 5) for the registered shader, cast to int32_t
    int32_t miracle_register_window_shader(
        int32_t plugin_handle, const miracle_shader_pass_t* passes, int32_t num_passes);

    /// Register a geometry shader for use in window rendering.
    ///
    /// \p source is the body of a GLSL ES 3.20 geometry shader that runs between
    /// the compositor's vertex and fragment stages, for both the window content and
    /// its border. It holds the layout qualifiers and `main`, and must not have a
    /// `#version` line:
    ///
    /// ```glsl
    /// layout(triangles) in;
    /// layout(triangle_strip, max_vertices = N) out;
    ///
    /// void main() {
    ///     for (int i = 0; i < 3; ++i)
    ///         emit(v_in[i].world, v_in[i].uv, v_in[i].local);
    ///     EndPrimitive();
    /// }
    /// ```
    ///
    /// The compositor provides:
    ///
    /// ```glsl
    /// in Varyings {
    ///     vec2 uv;     // pass through, interpolated
    ///     vec2 local;  // [0, 1] across the window, (0, 0) at the top left
    ///     vec4 world;  // position in screen pixels
    /// } v_in[];
    ///
    /// // Emits a vertex at a position in screen pixels.
    /// void emit(vec4 world, vec2 uv, vec2 local);
    ///
    /// uniform mat4 u_world_to_clip;  // what emit() projects with
    /// uniform vec4 u_window_rect;    // xy: top left of the window, zw: its size, in pixels
    /// uniform float u_time;          // seconds since the compositor started
    /// uniform float u_time_of_day;   // seconds since local midnight
    /// ```
    ///
    /// It may also declare any uniforms set with #miracle_window_set_shader_uniform.
    ///
    /// The content and the border only line up if the displacement is a function of
    /// `local`, `world` and the uniforms alone.
    ///
    /// If the shader fails to compile, the compositor logs a warning and draws the
    /// window without it.
    ///
    /// \param plugin_handle the registering plugin's handle (from
    ///                      `miracle_get_plugin_handle()`); the host uses it to remove
    ///                      the shader when the plugin unloads
    /// \param source     pointer to the GLSL source bytes
    /// \param source_len byte length of the source
    /// \returns unique uint8_t identifier (≥ 5) for the registered shader, cast to int32_t
    int32_t miracle_register_window_geometry_shader(
        int32_t plugin_handle, const char* source, int32_t source_len);

    /// Set or clear the full-screen (output) shader.
    ///
    /// Each pass defines `vec4 effect(vec2 uv)` and is applied as a post-process
    /// over the whole composited output. The contract is the same as for
    /// #miracle_register_window_shader, and passes are chained in the same
    /// way: `src` reads the output of the previous pass, `original` always reads
    /// the composited output, and `u_size` is the size of the output in pixels.
    /// Pass \p num_passes <= 0 to clear and revert to the configured
    /// `output_filter.shader_path`. The plugin's screen shader overrides the
    /// config path until cleared or the plugin unloads.
    ///
    /// \param plugin_handle the registering plugin's handle (from
    ///                      `miracle_get_plugin_handle()`); the host uses it to
    ///                      clear the shader when the plugin unloads
    /// \param passes     pointer to an array of #miracle_shader_pass_t descriptors, or NULL to clear
    /// \param num_passes number of elements in the array, or <= 0 to clear
    /// \returns 0 on success, -1 on error
    int32_t miracle_set_screen_shader(
        int32_t plugin_handle, const miracle_shader_pass_t* passes, int32_t num_passes);

    /// Register a namespace this plugin owns for IPC commands and events.
    ///
    /// A plugin may own at most one namespace, and each namespace may be owned by at most
    /// one plugin. IPC clients address commands to `{ "plugin": <namespace>, "payload": ... }`
    /// and subscribe to this plugin's events by that namespace.
    ///
    /// \param plugin_handle the registering plugin's handle (from `miracle_get_plugin_handle()`)
    /// \param ns   pointer to the namespace string bytes (not NUL-terminated)
    /// \param len  byte length of the namespace string
    /// \returns 0 on success, -1 if this plugin already owns a namespace or \p ns is taken
    int32_t miracle_plugin_register_namespace(int32_t plugin_handle, const char* ns, int32_t len);

    /// Publish an event on this plugin's registered namespace.
    ///
    /// The \p payload is delivered verbatim to every IPC client subscribed to this
    /// plugin's namespace, wrapped as `{ "plugin": <namespace>, "payload": <payload> }`.
    ///
    /// \param plugin_handle the publishing plugin's handle (from `miracle_get_plugin_handle()`)
    /// \param payload pointer to the JSON payload bytes (not NUL-terminated)
    /// \param len     byte length of the payload
    /// \returns 0 on success, -1 if this plugin owns no namespace
    int32_t miracle_plugin_publish_event(int32_t plugin_handle, const char* payload, int32_t len);

    /// Optional plugin export: handle an IPC command addressed to this plugin's namespace.
    ///
    /// The host writes the request payload's JSON bytes into WASM memory at \p buf_ptr
    /// (\p in_len bytes). The plugin reads them, and writes its JSON response back into the
    /// same buffer (capacity \p buf_cap bytes), returning the number of response bytes
    /// written. Return -1 to decline the command (the client receives success:false).
    ///
    /// int32_t handle_plugin_command(int32_t buf_ptr, int32_t in_len, int32_t buf_cap);

#ifdef __cplusplus
}
#endif

#endif // MIRACLE_WM_PLUGIN_H
