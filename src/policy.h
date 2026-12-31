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

#ifndef MIRACLE_POLICY_H
#define MIRACLE_POLICY_H

#include "animator.h"
#include "auto_restarting_launcher.h"
#include "binding_event_listener.h"
#include "command_controller.h"
#include "compositor_state.h"
#include "config.h"
#include "drag_and_drop_service.h"
#include "ipc_command_executor.h"
#include "ipc_connection_manager.h"
#include "mode_observer.h"
#include "move_service.h"
#include "output.h"
#include "plugin_bridge.h"
#include "resize_service.h"
#include "scratchpad.h"
#include "session_lock_observer.h"
#include "shutdown_request.h"
#include "window_allocation.h"
#include "window_id_map.h"
#include "window_manager_tools_window_controller.h"
#include "window_observer.h"
#include "workspace_manager.h"

#include <memory>
#include <miral/magnifier.h>
#include <miral/window_management_policy.h>
#include <miral/window_manager_tools.h>
#include <unordered_map>
#include <vector>

namespace miral
{
class ExternalClientLauncher;
}

namespace miracle
{

class ConfigObserverRegistrar;
class Container;
class AnimatorLoop;
class OutputManager;
class DyingSurfaceManager;
class OutputListenerMultiplexer;
class DisplayConfig;
class WindowObserverRegistrar;
class MagnifierWrapper;
class PluginManager;
class ShellApplicationManager;
class DebugOverlayController;
class OverviewController;

class Policy : public miral::WindowManagementPolicy
{
public:
    Policy(
        miral::WindowManagerTools const&,
        mir::Server&,
        miral::ExternalClientLauncher& external_client_launcher,
        std::shared_ptr<Config> const&,
        std::shared_ptr<CompositorState> const& state,
        std::shared_ptr<OutputListenerMultiplexer> const& output_listener,
        std::shared_ptr<DisplayConfig> const& display_config,
        std::shared_ptr<ConfigObserverRegistrar> const& config_observer_registrar,
        miral::Magnifier const& magnifier,
        std::shared_ptr<SamplerRegistry> const& sampler_registry,
        std::shared_ptr<SessionLockObserverRegistrar> const& session_lock_observer_registrar,
        std::shared_ptr<ShutdownRequest> const& shutdown_request);
    ~Policy() override;

    bool handle_keyboard_event(MirKeyboardEvent const* event) override;
    bool handle_pointer_event(MirPointerEvent const* event) override;
    auto place_new_window(
        miral::ApplicationInfo const& app_info,
        miral::WindowSpecification const& requested_specification) -> miral::WindowSpecification override;
    void advise_new_app(miral::ApplicationInfo& app_info) override;
    void advise_delete_app(miral::ApplicationInfo const& app_info) override;
    void advise_new_window(miral::WindowInfo const& window_info) override;
    void handle_window_ready(miral::WindowInfo& window_info) override;
    void advise_focus_gained(miral::WindowInfo const& window_info) override;
    void advise_focus_lost(miral::WindowInfo const& window_info) override;
    void advise_delete_window(miral::WindowInfo const& window_info) override;
    void advise_move_to(miral::WindowInfo const& window_info, geom::Point top_left) override;
    void advise_resize(miral::WindowInfo const& window_info, geom::Size const& new_size) override;
    void advise_output_create(miral::Output const& output) override;
    void advise_output_update(miral::Output const& updated, miral::Output const& original) override;
    void advise_output_delete(miral::Output const& output) override;
    void handle_modify_window(miral::WindowInfo& window_info, const miral::WindowSpecification& modifications) override;
#ifdef MIR_VERSION_2_29_OR_GREATER
    void handle_activate_window(miral::WindowInfo& window_info) override;
#else
    void handle_raise_window(miral::WindowInfo& window_info) override;
#endif
    auto confirm_placement_on_display(
        const miral::WindowInfo& window_info,
        MirWindowState new_state,
        const mir::geometry::Rectangle& new_placement) -> mir::geometry::Rectangle override;
    bool handle_touch_event(const MirTouchEvent* event) override;
    void handle_request_move(miral::WindowInfo& window_info, const MirInputEvent* input_event) override;
    void handle_request_resize(
        miral::WindowInfo& window_info,
        const MirInputEvent* input_event,
        MirResizeEdge edge) override;
    auto confirm_inherited_move(
        const miral::WindowInfo& window_info,
        mir::geometry::Displacement movement) -> mir::geometry::Rectangle override;
    void advise_application_zone_create(miral::Zone const& application_zone) override;
    void advise_application_zone_update(miral::Zone const& updated, miral::Zone const& original) override;
    void advise_application_zone_delete(miral::Zone const& application_zone) override;
    void advise_end() override;

    [[nodiscard]] std::shared_ptr<mir::MainLoop> const& main_loop() const { return main_loop_; }

    void override_binding_event_listener(BindingEventListener* listener) { binding_event_listener_ = listener; }

private:
    class Self;

    miral::WindowManagerTools tools;
    std::shared_ptr<Config> config;
    std::shared_ptr<CompositorState> state;
    std::shared_ptr<OutputListenerMultiplexer> output_listener;
    std::shared_ptr<ConfigObserverRegistrar> config_observer_registrar;
    std::shared_ptr<SessionLockObserverRegistrar> session_lock_observer_registrar;
    std::shared_ptr<ShutdownRequest> shutdown_request;
    std::shared_ptr<Animator> animator;
    std::shared_ptr<PluginManager> plugin_manager;
    std::shared_ptr<WindowIdMap> window_id_map_;
    std::shared_ptr<ApplicationIdMap> application_id_map_;
    std::shared_ptr<WindowManagerToolsWindowController> window_controller;
    std::shared_ptr<AutoRestartingLauncher> launcher;
    std::shared_ptr<WorkspaceObserverRegistrar> workspace_observer_registrar;
    std::shared_ptr<ModeObserverRegistrar> mode_observer_registrar;
    std::shared_ptr<ShellApplicationManager> shell_application_manager;
    std::shared_ptr<OutputManager> output_manager;
    std::shared_ptr<WorkspaceManager> workspace_manager;
    std::shared_ptr<Self> self;
    std::shared_ptr<Scratchpad> scratchpad_;
    std::shared_ptr<WindowObserverRegistrar> window_observer_registrar;
    std::shared_ptr<AbstractCommandController> command_controller;
    std::vector<ContainerScope> empty_scope;
    std::unique_ptr<DragAndDropService> drag_and_drop_service;
    std::unique_ptr<MoveService> move_service;
    std::unique_ptr<ResizeService> resize_service;
    std::shared_ptr<DebugOverlayController> debug_overlay_controller;
    std::shared_ptr<IpcCommandExecutor> ipc_command_executor;
    std::shared_ptr<IpcConnectionManager> ipc_connection_manager;
    BindingEventListener* binding_event_listener_;
    /// Push the fastest connected output's refresh rate to the animator loop.
    void update_animator_frame_rate();

    /// Tears down anything that owns input (the overview, a resize, a drag)
    /// and enters [WindowManagerMode::locked]. Must run under the window
    /// management lock.
    void on_session_locked();

    /// Leaves [WindowManagerMode::locked]. Must run under the window
    /// management lock.
    void on_session_unlocked();

    /// Launches \p command and reports the binding to IPC clients.
    void run_custom_key_command(CustomKeyCommand const& command, unsigned int modifiers, uint32_t keysym);

    std::unique_ptr<AnimatorLoop> animator_loop;
    /// Refresh rate of each connected output keyed by output id, so the
    /// animator can be paced to the fastest one.
    std::unordered_map<int, double> output_refresh_rates_;
    std::shared_ptr<mir::MainLoop> main_loop_;
    std::unique_ptr<DyingSurfaceManager> dying_surface_manager;
    std::unique_ptr<MagnifierWrapper> magnifier;
    std::unique_ptr<OverviewController> overview_controller;

    bool is_starting_ = true;
    AllocationHint pending_allocation;
    uint64_t next_application_id_ = 0;
};
}

#endif // MIRACLE_POLICY_H
