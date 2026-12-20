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

#define MIR_LOG_COMPONENT "plugin_manager"
#include "plugin_manager_impl.h"

#include "animation.h"
#include "compositor_state.h"
#include "container.h"
#include "plugin_bridge.h"
#include "render/shader_uniform.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <mir/log.h>
#include <miral/toolkit_event.h>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

using namespace miracle;

#if FEATURE_PLUGIN_SYSTEM
namespace
{
miracle_animation_type from_animateable_event(AnimateableEvent event)
{
    switch (event)
    {
    case AnimateableEvent::window_open:
        return miracle_animation_type_window_open;
    case AnimateableEvent::window_move:
        return miracle_animation_type_window_move;
    case AnimateableEvent::window_close:
        return miracle_animation_type_window_close;
    case AnimateableEvent::workspace_switch:
        return miracle_animation_type_workspace_switch;
    default:
        return miracle_animation_type_window_none;
    }
}

// RAII wrapper around WasmEdge_String so callers don't hand-balance every
// StringCreateByCString/StringDelete pair.
class WasmString
{
public:
    explicit WasmString(char const* s) :
        str_(WasmEdge_StringCreateByCString(s))
    {
    }
    ~WasmString() { WasmEdge_StringDelete(str_); }
    WasmString(WasmString const&) = delete;
    WasmString& operator=(WasmString const&) = delete;
    operator WasmEdge_String() const { return str_; }

private:
    WasmEdge_String str_;
};

// Find a module's "memory" export. Logs "<ctx>: memory not found" and returns
// nullptr on miss.
WasmEdge_MemoryInstanceContext* find_memory(
    WasmEdge_ModuleInstanceContext const* module, char const* ctx)
{
    if (!module)
    {
        mir::log_error("%s: module not found", ctx);
        return nullptr;
    }

    auto* memory = WasmEdge_ModuleInstanceFindMemory(module, WasmString("memory"));
    if (!memory)
        mir::log_error("%s: memory not found", ctx);
    return memory;
}

// Memory instance for the module that owns the current calling frame.
WasmEdge_MemoryInstanceContext* get_memory_from_frame(
    WasmEdge_CallingFrameContext const* frame, char const* ctx)
{
    return find_memory(WasmEdge_CallingFrameGetModuleInstance(frame), ctx);
}

// Find a named function export. Absence is normal (optional callbacks), so this
// does not log.
WasmEdge_FunctionInstanceContext const* find_function(
    WasmEdge_ModuleInstanceContext const* module, char const* name)
{
    return WasmEdge_ModuleInstanceFindFunction(module, WasmString(name));
}

// Invoke a function; logs "<ctx>: invocation failed" on error. Returns success.
bool invoke(
    WasmEdge_ExecutorContext* executor,
    WasmEdge_FunctionInstanceContext const* func,
    WasmEdge_Value const* params, uint32_t n_params,
    WasmEdge_Value* returns, uint32_t n_returns, char const* ctx)
{
    auto const r = WasmEdge_ExecutorInvoke(executor, func, params, n_params, returns, n_returns);
    if (!WasmEdge_ResultOK(r))
    {
        mir::log_error("%s: invocation failed: %s", ctx, WasmEdge_ResultGetMessage(r));
        return false;
    }
    return true;
}

// Lays out blobs sequentially in a module's linear memory starting at `base`,
// tracking the cursor so callers don't recompute offsets. Logs on failure.
class WasmWriter
{
public:
    WasmWriter(WasmEdge_MemoryInstanceContext* memory, uint32_t base) :
        memory_(memory),
        cursor_(base)
    {
    }

    // Copy `size` bytes into memory, returning the pointer written to and
    // advancing the cursor. Returns nullopt (and logs) on failure.
    std::optional<uint32_t> write(void const* data, uint32_t size, char const* ctx)
    {
        uint32_t const ptr = cursor_;
        auto const r = WasmEdge_MemoryInstanceSetData(
            memory_, static_cast<uint8_t const*>(data), ptr, size);
        if (!WasmEdge_ResultOK(r))
        {
            mir::log_error("%s: failed to write %u bytes to WASM memory: %s",
                ctx, size, WasmEdge_ResultGetMessage(r));
            return std::nullopt;
        }
        cursor_ += size;
        return ptr;
    }

    // Copy a string's bytes (no NUL terminator). An empty string writes nothing
    // but still yields the current cursor with length 0.
    std::optional<uint32_t> write_string(std::string_view s, char const* ctx)
    {
        uint32_t const ptr = cursor_;
        if (s.empty())
            return ptr;
        return write(s.data(), static_cast<uint32_t>(s.size()), ctx);
    }

    uint32_t cursor() const { return cursor_; }

private:
    WasmEdge_MemoryInstanceContext* memory_;
    uint32_t cursor_;
};

// Copy `data` to out_ptr, then a NUL-terminated `name` into the name buffer with
// a bounds check. Sets returns[0] = 0 on success, -1 if the name doesn't fit.
// Always returns WasmEdge_Result_Success.
WasmEdge_Result write_handle_with_name(
    WasmEdge_MemoryInstanceContext* memory,
    int32_t out_ptr, void const* data, size_t size,
    int32_t name_ptr, int32_t name_len, std::string_view name,
    WasmEdge_Value* returns, char const* ctx)
{
    uint8_t* mem_base = WasmEdge_MemoryInstanceGetPointer(memory, 0, 0);
    std::memcpy(mem_base + out_ptr, data, size);

    if (name.size() + 1 > static_cast<size_t>(name_len))
    {
        mir::log_error("%s: buffer too small (%zu > %d)", ctx, name.size() + 1, name_len);
        returns[0] = WasmEdge_ValueGenI32(-1);
        return WasmEdge_Result_Success;
    }

    char* name_buf = reinterpret_cast<char*>(mem_base + name_ptr);
    if (!name.empty())
        std::memcpy(name_buf, name.data(), name.size());
    name_buf[name.size()] = '\0';

    returns[0] = WasmEdge_ValueGenI32(0);
    return WasmEdge_Result_Success;
}

// Struct-only variant: copy `data` to out_ptr, set returns[0] = 0.
WasmEdge_Result write_handle(
    WasmEdge_MemoryInstanceContext* memory,
    int32_t out_ptr, void const* data, size_t size, WasmEdge_Value* returns)
{
    uint8_t* mem_base = WasmEdge_MemoryInstanceGetPointer(memory, 0, 0);
    std::memcpy(mem_base + out_ptr, data, size);
    returns[0] = WasmEdge_ValueGenI32(0);
    return WasmEdge_Result_Success;
}

// Read an array of {ptr,len} string descriptors from WASM memory into host
// strings.
std::vector<std::string> read_string_array(
    WasmEdge_MemoryInstanceContext* memory, int32_t array_ptr, int32_t count)
{
    uint8_t* mem_base = WasmEdge_MemoryInstanceGetPointer(memory, 0, 0);
    struct PassDescriptor
    {
        int32_t ptr;
        int32_t len;
    };
    auto const* descriptors = reinterpret_cast<PassDescriptor const*>(mem_base + array_ptr);

    std::vector<std::string> result;
    result.reserve(static_cast<size_t>(count));
    for (int32_t i = 0; i < count; ++i)
        result.emplace_back(reinterpret_cast<char const*>(mem_base + descriptors[i].ptr), descriptors[i].len);
    return result;
}

WasmEdge_Result host_miracle_window_info_get_application(
    void* data,
    WasmEdge_CallingFrameContext const* frame,
    WasmEdge_Value const* params,
    WasmEdge_Value* returns)
{
    auto* memory = get_memory_from_frame(frame, "host_miracle_window_info_get_application");
    if (!memory)
        return WasmEdge_Result_Fail;

    auto const bridge = static_cast<PluginBridge*>(data);
    int64_t const window_info_address = WasmEdge_ValueGetI64(params[0]);
    int32_t const name_buffer_ptr = WasmEdge_ValueGetI32(params[1]);
    int32_t const name_buffer_length = WasmEdge_ValueGetI32(params[2]);

    auto const application = bridge->application_from_window(window_info_address);

    uint8_t* mem_base = WasmEdge_MemoryInstanceGetPointer(memory, 0, 0);
    char* name_buf = reinterpret_cast<char*>(mem_base + name_buffer_ptr);

    // Get the application name from host memory
    char const* app_name = application.application_name;
    size_t const name_len = app_name ? std::strlen(app_name) : 0;

    // Check if name fits in buffer (need space for null terminator)
    if (name_len + 1 > static_cast<size_t>(name_buffer_length))
    {
        mir::log_error("host_miracle_window_info_get_application: buffer too small (%zu > %d)",
            name_len + 1, name_buffer_length);
        returns[0] = WasmEdge_ValueGenI64(-1);
        return WasmEdge_Result_Success;
    }

    // Copy name to WASM linear memory
    if (app_name)
        std::memcpy(name_buf, app_name, name_len);
    name_buf[name_len] = '\0';

    // Return the internal ID (WASM already knows the name_buffer_ptr)
    returns[0] = WasmEdge_ValueGenI64(static_cast<int64_t>(application.internal));
    return WasmEdge_Result_Success;
}

WasmEdge_Result host_miracle_num_outputs(
    void* data,
    WasmEdge_CallingFrameContext const*,
    WasmEdge_Value const*,
    WasmEdge_Value* returns)
{
    auto const bridge = static_cast<PluginBridge*>(data);
    returns[0] = WasmEdge_ValueGenI32(bridge->num_outputs());
    return WasmEdge_Result_Success;
}

WasmEdge_Result return_output_internal(
    WasmEdge_MemoryInstanceContext* memory,
    int32_t const out_ptr,
    int32_t const name_buffer_ptr,
    int32_t const name_buffer_length,
    WasmEdge_Value* returns,
    PluginBridge::OutputResult const& output)
{
    return write_handle_with_name(memory, out_ptr, &output.output, sizeof(output.output),
        name_buffer_ptr, name_buffer_length, output.name, returns, "host_miracle_get_output_at");
}

WasmEdge_Result host_miracle_get_output_at(
    void* data,
    WasmEdge_CallingFrameContext const* frame,
    WasmEdge_Value const* params,
    WasmEdge_Value* returns)
{
    auto* memory = get_memory_from_frame(frame, "host_miracle_get_output_at");
    if (!memory)
        return WasmEdge_Result_Fail;

    auto const bridge = static_cast<PluginBridge*>(data);
    uint32_t const index = WasmEdge_ValueGetI32(params[0]);
    int32_t const out_ptr = WasmEdge_ValueGetI32(params[1]);
    int32_t const name_buffer_ptr = WasmEdge_ValueGetI32(params[2]);
    int32_t const name_buffer_length = WasmEdge_ValueGetI32(params[3]);

    auto const output = bridge->output_at(index);
    return return_output_internal(memory, out_ptr, name_buffer_ptr, name_buffer_length, returns, output);
}

WasmEdge_Result host_miracle_workspace_get_output(
    void* data,
    WasmEdge_CallingFrameContext const* frame,
    WasmEdge_Value const* params,
    WasmEdge_Value* returns)
{
    auto* memory = get_memory_from_frame(frame, "host_miracle_workspace_get_output");
    if (!memory)
        return WasmEdge_Result_Fail;

    auto const bridge = static_cast<PluginBridge*>(data);
    uint64_t const workspace_address_ptr = WasmEdge_ValueGetI64(params[0]);
    int32_t const out_ptr = WasmEdge_ValueGetI32(params[1]);
    int32_t const name_buffer_ptr = WasmEdge_ValueGetI32(params[2]);
    int32_t const name_buffer_length = WasmEdge_ValueGetI32(params[3]);

    auto const output = bridge->output_from_workspace(workspace_address_ptr);
    return return_output_internal(memory, out_ptr, name_buffer_ptr, name_buffer_length, returns, output);
}

WasmEdge_Result host_miracle_window_info_get_workspace(
    void* data,
    WasmEdge_CallingFrameContext const* frame,
    WasmEdge_Value const* params,
    WasmEdge_Value* returns)
{
    auto* memory = get_memory_from_frame(frame, "host_miracle_window_info_get_workspace");
    if (!memory)
        return WasmEdge_Result_Fail;

    auto const bridge = static_cast<PluginBridge*>(data);
    uint64_t const window_address = WasmEdge_ValueGetI64(params[0]);
    int32_t const out_ptr = WasmEdge_ValueGetI32(params[1]);
    int32_t const name_buffer_ptr = WasmEdge_ValueGetI32(params[2]);
    int32_t const name_buffer_length = WasmEdge_ValueGetI32(params[3]);

    auto const workspace = bridge->workspace_from_window(window_address);
    return write_handle_with_name(memory, out_ptr, &workspace.workspace, sizeof(workspace.workspace),
        name_buffer_ptr, name_buffer_length, workspace.name.value_or(""), returns,
        "host_miracle_window_info_get_workspace");
}

WasmEdge_Result host_miracle_workspace_get_tree(
    void* data,
    WasmEdge_CallingFrameContext const* frame,
    WasmEdge_Value const* params,
    WasmEdge_Value* returns)
{
    auto* memory = get_memory_from_frame(frame, "host_miracle_workspace_get_tree");
    if (!memory)
        return WasmEdge_Result_Fail;

    auto const bridge = static_cast<PluginBridge*>(data);
    uint64_t const workspace_address = WasmEdge_ValueGetI64(params[0]);
    int32_t const out_ptr = WasmEdge_ValueGetI32(params[1]);

    auto const container = bridge->root_tree(workspace_address);
    return write_handle(memory, out_ptr, &container, sizeof(container), returns);
}

WasmEdge_Result host_miracle_container_get_child_at(
    void* data,
    WasmEdge_CallingFrameContext const* frame,
    WasmEdge_Value const* params,
    WasmEdge_Value* returns)
{
    auto* memory = get_memory_from_frame(frame, "host_miracle_container_get_child_at");
    if (!memory)
        return WasmEdge_Result_Fail;

    auto const bridge = static_cast<PluginBridge*>(data);
    uint64_t const container_address = WasmEdge_ValueGetI64(params[0]);
    uint32_t const index = WasmEdge_ValueGetI32(params[1]);
    int32_t const out_ptr = WasmEdge_ValueGetI32(params[2]);

    auto const container = bridge->child_at(container_address, index);
    return write_handle(memory, out_ptr, &container, sizeof(container), returns);
}

WasmEdge_Result host_miracle_window_info_get_container(
    void* data,
    WasmEdge_CallingFrameContext const* frame,
    WasmEdge_Value const* params,
    WasmEdge_Value* returns)
{
    auto* memory = get_memory_from_frame(frame, "host_miracle_window_info_get_container");
    if (!memory)
        return WasmEdge_Result_Fail;

    auto const bridge = static_cast<PluginBridge*>(data);
    uint64_t const window_address = WasmEdge_ValueGetI64(params[0]);
    int32_t const out_ptr = WasmEdge_ValueGetI32(params[1]);

    auto const container = bridge->container_from_window(window_address);
    if (container.internal == 0)
    {
        returns[0] = WasmEdge_ValueGenI32(-1);
        return WasmEdge_Result_Success;
    }

    return write_handle(memory, out_ptr, &container, sizeof(container), returns);
}

WasmEdge_Result host_miracle_container_get_parent(
    void* data,
    WasmEdge_CallingFrameContext const* frame,
    WasmEdge_Value const* params,
    WasmEdge_Value* returns)
{
    auto* memory = get_memory_from_frame(frame, "host_miracle_container_get_parent");
    if (!memory)
        return WasmEdge_Result_Fail;

    auto const bridge = static_cast<PluginBridge*>(data);
    uint64_t const container_address = WasmEdge_ValueGetI64(params[0]);
    int32_t const out_ptr = WasmEdge_ValueGetI32(params[1]);

    auto const parent = bridge->parent_from_container(container_address);
    if (parent.internal == 0)
    {
        returns[0] = WasmEdge_ValueGenI32(-1);
        return WasmEdge_Result_Success;
    }

    return write_handle(memory, out_ptr, &parent, sizeof(parent), returns);
}

WasmEdge_Result host_miracle_container_get_window(
    void* data,
    WasmEdge_CallingFrameContext const* frame,
    WasmEdge_Value const* params,
    WasmEdge_Value* returns)
{
    auto* memory = get_memory_from_frame(frame, "host_miracle_container_get_window");
    if (!memory)
        return WasmEdge_Result_Fail;

    auto const bridge = static_cast<PluginBridge*>(data);
    uint64_t const container_address = WasmEdge_ValueGetI64(params[0]);
    int32_t const out_ptr = WasmEdge_ValueGetI32(params[1]);
    int32_t const name_buffer_ptr = WasmEdge_ValueGetI32(params[2]);
    int32_t const name_buffer_length = WasmEdge_ValueGetI32(params[3]);

    auto const window = bridge->get_window(container_address);
    return write_handle_with_name(memory, out_ptr, &window.window_info, sizeof(window.window_info),
        name_buffer_ptr, name_buffer_length, window.name, returns,
        "host_miracle_container_get_window");
}

WasmEdge_Result host_miracle_request_workspace(
    void* data,
    WasmEdge_CallingFrameContext const* frame,
    WasmEdge_Value const* params,
    WasmEdge_Value* returns)
{
    auto* memory = get_memory_from_frame(frame, "host_miracle_request_workspace");
    if (!memory)
        return WasmEdge_Result_Fail;

    auto const bridge = static_cast<PluginBridge*>(data);
    int32_t const has_number = WasmEdge_ValueGetI32(params[0]);
    int32_t const number = WasmEdge_ValueGetI32(params[1]);
    int32_t const name_in_ptr = WasmEdge_ValueGetI32(params[2]);
    int32_t const name_in_len = WasmEdge_ValueGetI32(params[3]);
    int32_t const out_workspace_ptr = WasmEdge_ValueGetI32(params[4]);
    int32_t const out_name_buf_ptr = WasmEdge_ValueGetI32(params[5]);
    int32_t const out_name_buf_len = WasmEdge_ValueGetI32(params[6]);
    int32_t const focus_workspace = WasmEdge_ValueGetI32(params[7]);

    std::optional<int> num;
    if (has_number)
        num = number;

    std::optional<std::string> name;
    if (name_in_ptr != 0 && name_in_len > 0)
    {
        uint8_t* mem_base = WasmEdge_MemoryInstanceGetPointer(memory, 0, 0);
        char const* name_str = reinterpret_cast<char const*>(mem_base + name_in_ptr);
        name = std::string(name_str, name_in_len);
    }

    auto const workspace = bridge->request_workspace(num, name, focus_workspace != 0);
    if (!workspace.workspace.is_set)
    {
        returns[0] = WasmEdge_ValueGenI32(-1);
        return WasmEdge_Result_Success;
    }

    return write_handle_with_name(memory, out_workspace_ptr, &workspace.workspace, sizeof(workspace.workspace),
        out_name_buf_ptr, out_name_buf_len, workspace.name.value_or(""), returns,
        "host_miracle_request_workspace");
}

WasmEdge_Result host_miracle_get_active_workspace(
    void* data,
    WasmEdge_CallingFrameContext const* frame,
    WasmEdge_Value const* params,
    WasmEdge_Value* returns)
{
    auto* memory = get_memory_from_frame(frame, "host_miracle_get_active_workspace");
    if (!memory)
        return WasmEdge_Result_Fail;

    auto const bridge = static_cast<PluginBridge*>(data);
    int32_t const out_ptr = WasmEdge_ValueGetI32(params[0]);
    int32_t const name_buffer_ptr = WasmEdge_ValueGetI32(params[1]);
    int32_t const name_buffer_length = WasmEdge_ValueGetI32(params[2]);

    auto const workspace = bridge->active_workspace();
    if (!workspace.workspace.is_set)
    {
        returns[0] = WasmEdge_ValueGenI32(-1);
        return WasmEdge_Result_Success;
    }

    return write_handle_with_name(memory, out_ptr, &workspace.workspace, sizeof(workspace.workspace),
        name_buffer_ptr, name_buffer_length, workspace.name.value_or(""), returns,
        "host_miracle_get_active_workspace");
}

WasmEdge_Result host_miracle_output_get_workspace(
    void* data,
    WasmEdge_CallingFrameContext const* frame,
    WasmEdge_Value const* params,
    WasmEdge_Value* returns)
{
    auto* memory = get_memory_from_frame(frame, "host_miracle_output_get_workspace");
    if (!memory)
        return WasmEdge_Result_Fail;

    auto const bridge = static_cast<PluginBridge*>(data);
    uint64_t const output_address = WasmEdge_ValueGetI64(params[0]);
    uint32_t const index = WasmEdge_ValueGetI32(params[1]);
    int32_t const out_ptr = WasmEdge_ValueGetI32(params[2]);
    int32_t const name_buffer_ptr = WasmEdge_ValueGetI32(params[3]);
    int32_t const name_buffer_length = WasmEdge_ValueGetI32(params[4]);

    auto const workspace = bridge->workspace_on_output_at_index(output_address, index);
    return write_handle_with_name(memory, out_ptr, &workspace.workspace, sizeof(workspace.workspace),
        name_buffer_ptr, name_buffer_length, workspace.name.value_or(""), returns,
        "host_miracle_output_get_workspace");
}

WasmEdge_Result host_miracle_num_managed_windows(
    void* data,
    WasmEdge_CallingFrameContext const*,
    WasmEdge_Value const* params,
    WasmEdge_Value* returns)
{
    auto const bridge = static_cast<PluginBridge*>(data);
    uint32_t const plugin_handle = WasmEdge_ValueGetI32(params[0]);
    returns[0] = WasmEdge_ValueGenI32(bridge->num_managed_windows(plugin_handle));
    return WasmEdge_Result_Success;
}

WasmEdge_Result host_miracle_get_managed_window_at(
    void* data,
    WasmEdge_CallingFrameContext const* frame,
    WasmEdge_Value const* params,
    WasmEdge_Value* returns)
{
    auto* memory = get_memory_from_frame(frame, "host_miracle_get_managed_window_at");
    if (!memory)
        return WasmEdge_Result_Fail;

    auto const bridge = static_cast<PluginBridge*>(data);
    uint32_t const plugin_handle = WasmEdge_ValueGetI32(params[0]);
    uint32_t const index = WasmEdge_ValueGetI32(params[1]);
    int32_t const out_ptr = WasmEdge_ValueGetI32(params[2]);
    int32_t const name_buffer_ptr = WasmEdge_ValueGetI32(params[3]);
    int32_t const name_buffer_length = WasmEdge_ValueGetI32(params[4]);

    auto const window = bridge->get_managed_window_at(plugin_handle, index);
    return write_handle_with_name(memory, out_ptr, &window.window_info, sizeof(window.window_info),
        name_buffer_ptr, name_buffer_length, window.name, returns,
        "host_miracle_get_managed_window_at");
}

WasmEdge_Result host_miracle_window_set_state(
    void* data,
    WasmEdge_CallingFrameContext const*,
    WasmEdge_Value const* params,
    WasmEdge_Value* returns)
{
    auto const bridge = static_cast<PluginBridge*>(data);
    int64_t const window_internal = WasmEdge_ValueGetI64(params[0]);
    int32_t const state = WasmEdge_ValueGetI32(params[1]);
    returns[0] = WasmEdge_ValueGenI32(bridge->window_set_state(static_cast<uint64_t>(window_internal), state));
    return WasmEdge_Result_Success;
}

WasmEdge_Result host_miracle_window_set_workspace(
    void* data,
    WasmEdge_CallingFrameContext const*,
    WasmEdge_Value const* params,
    WasmEdge_Value* returns)
{
    auto const bridge = static_cast<PluginBridge*>(data);
    int64_t const window_internal = WasmEdge_ValueGetI64(params[0]);
    int64_t const workspace_internal = WasmEdge_ValueGetI64(params[1]);
    returns[0] = WasmEdge_ValueGenI32(bridge->window_set_workspace(
        static_cast<uint64_t>(window_internal), static_cast<uint64_t>(workspace_internal)));
    return WasmEdge_Result_Success;
}

WasmEdge_Result host_miracle_window_set_rectangle(
    void* data,
    WasmEdge_CallingFrameContext const*,
    WasmEdge_Value const* params,
    WasmEdge_Value* returns)
{
    auto const bridge = static_cast<PluginBridge*>(data);
    int64_t const window_internal = WasmEdge_ValueGetI64(params[0]);
    int32_t const x = WasmEdge_ValueGetI32(params[1]);
    int32_t const y = WasmEdge_ValueGetI32(params[2]);
    int32_t const width = WasmEdge_ValueGetI32(params[3]);
    int32_t const height = WasmEdge_ValueGetI32(params[4]);
    int32_t const animate = WasmEdge_ValueGetI32(params[5]);
    returns[0] = WasmEdge_ValueGenI32(bridge->window_set_rectangle(
        static_cast<uint64_t>(window_internal), x, y, width, height, animate != 0));
    return WasmEdge_Result_Success;
}

WasmEdge_Result host_miracle_window_set_transform(
    void* data,
    WasmEdge_CallingFrameContext const* frame,
    WasmEdge_Value const* params,
    WasmEdge_Value* returns)
{
    auto* memory = get_memory_from_frame(frame, "host_miracle_window_set_transform");
    if (!memory)
        return WasmEdge_Result_Fail;

    auto const bridge = static_cast<PluginBridge*>(data);
    int64_t const window_internal = WasmEdge_ValueGetI64(params[0]);
    int32_t const transform_ptr = WasmEdge_ValueGetI32(params[1]);

    uint8_t* mem_base = WasmEdge_MemoryInstanceGetPointer(memory, 0, 0);
    float const* transform = reinterpret_cast<float const*>(mem_base + transform_ptr);

    returns[0] = WasmEdge_ValueGenI32(bridge->window_set_transform(static_cast<uint64_t>(window_internal), transform));
    return WasmEdge_Result_Success;
}

WasmEdge_Result host_miracle_window_set_alpha(
    void* data,
    WasmEdge_CallingFrameContext const* frame,
    WasmEdge_Value const* params,
    WasmEdge_Value* returns)
{
    auto* memory = get_memory_from_frame(frame, "host_miracle_window_set_alpha");
    if (!memory)
        return WasmEdge_Result_Fail;

    auto const bridge = static_cast<PluginBridge*>(data);
    int64_t const window_internal = WasmEdge_ValueGetI64(params[0]);
    int32_t const alpha_ptr = WasmEdge_ValueGetI32(params[1]);

    uint8_t* mem_base = WasmEdge_MemoryInstanceGetPointer(memory, 0, 0);
    float const alpha = *reinterpret_cast<float const*>(mem_base + alpha_ptr);

    returns[0] = WasmEdge_ValueGenI32(bridge->window_set_alpha(static_cast<uint64_t>(window_internal), alpha));
    return WasmEdge_Result_Success;
}

WasmEdge_Result host_miracle_window_request_focus(
    void* data,
    WasmEdge_CallingFrameContext const*,
    WasmEdge_Value const* params,
    WasmEdge_Value* returns)
{
    auto const bridge = static_cast<PluginBridge*>(data);
    int64_t const window_internal = WasmEdge_ValueGetI64(params[0]);
    returns[0] = WasmEdge_ValueGenI32(
        bridge->window_request_focus(static_cast<uint64_t>(window_internal)));
    return WasmEdge_Result_Success;
}

WasmEdge_Result host_miracle_window_set_shader_id(
    void* data,
    WasmEdge_CallingFrameContext const*,
    WasmEdge_Value const* params,
    WasmEdge_Value* returns)
{
    auto const bridge = static_cast<PluginBridge*>(data);
    int64_t const window_internal = WasmEdge_ValueGetI64(params[0]);
    int32_t const shader_id = WasmEdge_ValueGetI32(params[1]);
    returns[0] = WasmEdge_ValueGenI32(
        bridge->window_set_shader_id(static_cast<uint64_t>(window_internal), shader_id));
    return WasmEdge_Result_Success;
}

WasmEdge_Result host_miracle_window_set_movable(
    void* data,
    WasmEdge_CallingFrameContext const*,
    WasmEdge_Value const* params,
    WasmEdge_Value* returns)
{
    auto const bridge = static_cast<PluginBridge*>(data);
    int64_t const window_internal = WasmEdge_ValueGetI64(params[0]);
    int32_t const movable = WasmEdge_ValueGetI32(params[1]);
    returns[0] = WasmEdge_ValueGenI32(
        bridge->window_set_movable(static_cast<uint64_t>(window_internal), movable != 0));
    return WasmEdge_Result_Success;
}

WasmEdge_Result host_miracle_get_plugin_userdata(
    void* data,
    WasmEdge_CallingFrameContext const* frame,
    WasmEdge_Value const* params,
    WasmEdge_Value* returns)
{
    auto const bridge = static_cast<PluginBridge*>(data);
    uint32_t const handle = static_cast<uint32_t>(WasmEdge_ValueGetI32(params[0]));
    int32_t const buf_ptr = WasmEdge_ValueGetI32(params[1]);
    int32_t const buf_len = WasmEdge_ValueGetI32(params[2]);

    auto const* userdata = bridge->get_plugin_userdata(handle);
    if (!userdata || userdata->empty())
    {
        returns[0] = WasmEdge_ValueGenI32(0);
        return WasmEdge_Result_Success;
    }
    if (userdata->size() + 1 > static_cast<size_t>(buf_len))
    {
        returns[0] = WasmEdge_ValueGenI32(-1);
        return WasmEdge_Result_Success;
    }
    auto* memory = get_memory_from_frame(frame, "host_miracle_get_plugin_userdata");
    if (!memory)
        return WasmEdge_Result_Fail;
    uint8_t* mem_base = WasmEdge_MemoryInstanceGetPointer(memory, 0, 0);
    char* buf = reinterpret_cast<char*>(mem_base + buf_ptr);
    std::memcpy(buf, userdata->data(), userdata->size());
    buf[userdata->size()] = '\0';
    returns[0] = WasmEdge_ValueGenI32(static_cast<int32_t>(userdata->size()));
    return WasmEdge_Result_Success;
}

WasmEdge_ConfigureContext* create_configure_context()
{
    auto const context = WasmEdge_ConfigureCreate();
    WasmEdge_ConfigureAddHostRegistration(context, WasmEdge_HostRegistration_Wasi);
    return context;
}

// Helper to create a function type
WasmEdge_FunctionTypeContext* create_func_type(
    std::vector<WasmEdge_ValType> const& params,
    std::vector<WasmEdge_ValType> const& returns)
{
    return WasmEdge_FunctionTypeCreate(
        params.data(), static_cast<uint32_t>(params.size()),
        returns.data(), static_cast<uint32_t>(returns.size()));
}

WasmEdge_Result host_miracle_window_set_geometry_shader_id(
    void* data,
    WasmEdge_CallingFrameContext const*,
    WasmEdge_Value const* params,
    WasmEdge_Value* returns)
{
    auto const bridge = static_cast<PluginBridge*>(data);
    int64_t const window_internal = WasmEdge_ValueGetI64(params[0]);
    int32_t const geometry_shader_id = WasmEdge_ValueGetI32(params[1]);
    returns[0] = WasmEdge_ValueGenI32(
        bridge->window_set_geometry_shader_id(static_cast<uint64_t>(window_internal), geometry_shader_id));
    return WasmEdge_Result_Success;
}

WasmEdge_Result host_miracle_window_set_shader_uniform(
    void* data,
    WasmEdge_CallingFrameContext const* frame,
    WasmEdge_Value const* params,
    WasmEdge_Value* returns)
{
    auto* memory = get_memory_from_frame(frame, "host_miracle_window_set_shader_uniform");
    if (!memory)
        return WasmEdge_Result_Fail;

    auto const bridge = static_cast<PluginBridge*>(data);
    int64_t const window_internal = WasmEdge_ValueGetI64(params[0]);
    int32_t const name_ptr = WasmEdge_ValueGetI32(params[1]);
    int32_t const name_len = WasmEdge_ValueGetI32(params[2]);
    uint32_t const type_param = static_cast<uint32_t>(WasmEdge_ValueGetI32(params[3]));
    int32_t const value_ptr = WasmEdge_ValueGetI32(params[4]);

    auto const type = ShaderUniform::type_from(type_param);
    if (!type || name_len <= 0 || name_len > static_cast<int32_t>(ShaderUniform::max_name_length))
    {
        returns[0] = WasmEdge_ValueGenI32(-1);
        return WasmEdge_Result_Success;
    }

    auto const* const name = WasmEdge_MemoryInstanceGetPointerConst(
        memory, static_cast<uint32_t>(name_ptr), static_cast<uint32_t>(name_len));
    // Copied rather than read in place, as the plugin need not align the value.
    std::array<std::byte, 16 * sizeof(float)> value;
    auto const r = WasmEdge_MemoryInstanceGetData(
        memory,
        reinterpret_cast<uint8_t*>(value.data()),
        static_cast<uint32_t>(value_ptr),
        static_cast<uint32_t>(ShaderUniform::value_size(*type)));
    if (!name || !WasmEdge_ResultOK(r))
    {
        mir::log_error("host_miracle_window_set_shader_uniform: name or value is out of bounds");
        returns[0] = WasmEdge_ValueGenI32(-1);
        return WasmEdge_Result_Success;
    }

    returns[0] = WasmEdge_ValueGenI32(bridge->window_set_shader_uniform(
        static_cast<uint64_t>(window_internal),
        std::string_view(reinterpret_cast<char const*>(name), static_cast<size_t>(name_len)),
        type_param,
        value.data()));
    return WasmEdge_Result_Success;
}

WasmEdge_Result host_miracle_window_clear_shader_uniform(
    void* data,
    WasmEdge_CallingFrameContext const* frame,
    WasmEdge_Value const* params,
    WasmEdge_Value* returns)
{
    auto* memory = get_memory_from_frame(frame, "host_miracle_window_clear_shader_uniform");
    if (!memory)
        return WasmEdge_Result_Fail;

    auto const bridge = static_cast<PluginBridge*>(data);
    int64_t const window_internal = WasmEdge_ValueGetI64(params[0]);
    int32_t const name_ptr = WasmEdge_ValueGetI32(params[1]);
    int32_t const name_len = WasmEdge_ValueGetI32(params[2]);

    // A zero length clears every uniform. In WASM, NULL is a valid offset, so
    // only the length is checked.
    std::optional<std::string_view> name;
    if (name_len != 0)
    {
        auto const* const bytes = name_len < 0
            ? nullptr
            : WasmEdge_MemoryInstanceGetPointerConst(memory, static_cast<uint32_t>(name_ptr), static_cast<uint32_t>(name_len));
        if (!bytes)
        {
            mir::log_error("host_miracle_window_clear_shader_uniform: name is out of bounds");
            returns[0] = WasmEdge_ValueGenI32(-1);
            return WasmEdge_Result_Success;
        }
        name = std::string_view(reinterpret_cast<char const*>(bytes), static_cast<size_t>(name_len));
    }

    returns[0] = WasmEdge_ValueGenI32(
        bridge->window_clear_shader_uniform(static_cast<uint64_t>(window_internal), name));
    return WasmEdge_Result_Success;
}

WasmEdge_Result host_miracle_cancel_custom_animation(
    void* data,
    WasmEdge_CallingFrameContext const*,
    WasmEdge_Value const* params,
    WasmEdge_Value* returns)
{
    auto const bridge = static_cast<PluginBridge*>(data);
    int32_t const plugin_handle = WasmEdge_ValueGetI32(params[0]);
    int32_t const animation_id = WasmEdge_ValueGetI32(params[1]);
    returns[0] = WasmEdge_ValueGenI32(bridge->cancel_custom_animation(
        static_cast<uint32_t>(plugin_handle), static_cast<uint32_t>(animation_id)));
    return WasmEdge_Result_Success;
}

WasmEdge_Result host_miracle_register_window_geometry_shader(
    void* data,
    WasmEdge_CallingFrameContext const* frame,
    WasmEdge_Value const* params,
    WasmEdge_Value* returns)
{
    auto* memory = get_memory_from_frame(frame, "host_miracle_register_window_geometry_shader");
    if (!memory)
        return WasmEdge_Result_Fail;

    auto const bridge = static_cast<PluginBridge*>(data);
    int32_t const plugin_handle = WasmEdge_ValueGetI32(params[0]);
    int32_t const source_ptr = WasmEdge_ValueGetI32(params[1]);
    int32_t const source_len = WasmEdge_ValueGetI32(params[2]);

    auto const* const source = source_len < 0
        ? nullptr
        : WasmEdge_MemoryInstanceGetPointerConst(memory, static_cast<uint32_t>(source_ptr), static_cast<uint32_t>(source_len));
    if (!source)
    {
        mir::log_error("host_miracle_register_window_geometry_shader: source is out of bounds");
        returns[0] = WasmEdge_ValueGenI32(-1);
        return WasmEdge_Result_Success;
    }

    auto const id = bridge->register_window_geometry_shader(
        std::string(reinterpret_cast<char const*>(source), static_cast<size_t>(source_len)),
        static_cast<uint32_t>(plugin_handle));
    returns[0] = WasmEdge_ValueGenI32(static_cast<int32_t>(id));
    return WasmEdge_Result_Success;
}

WasmEdge_Result host_miracle_queue_custom_animation(
    void* data,
    WasmEdge_CallingFrameContext const* frame,
    WasmEdge_Value const* params,
    WasmEdge_Value* returns)
{
    auto* ctx = static_cast<PluginManagerImpl::HostFunctionData*>(data);
    auto* memory = get_memory_from_frame(frame, "host_miracle_queue_custom_animation");
    if (!memory)
    {
        returns[0] = WasmEdge_ValueGenI32(-1);
        return WasmEdge_Result_Success;
    }

    int32_t const plugin_handle = WasmEdge_ValueGetI32(params[0]);
    int32_t const out_animation_id_ptr = WasmEdge_ValueGetI32(params[1]);
    int32_t const duration_seconds_ptr = WasmEdge_ValueGetI32(params[2]);

    float duration_seconds = 0.0f;
    auto const r2 = WasmEdge_MemoryInstanceGetData(
        memory,
        reinterpret_cast<uint8_t*>(&duration_seconds),
        static_cast<uint32_t>(duration_seconds_ptr),
        sizeof(float));
    if (!WasmEdge_ResultOK(r2))
    {
        mir::log_error("host_miracle_queue_custom_animation: failed to read duration_seconds");
        returns[0] = WasmEdge_ValueGenI32(-1);
        return WasmEdge_Result_Success;
    }

    uint32_t animation_id = 0;
    int32_t const result = ctx->bridge->queue_custom_animation(
        static_cast<PluginHandle>(plugin_handle),
        &animation_id,
        ctx->manager,
        duration_seconds);

    if (result == 0)
    {
        auto const r = WasmEdge_MemoryInstanceSetData(
            memory,
            reinterpret_cast<uint8_t*>(&animation_id),
            static_cast<uint32_t>(out_animation_id_ptr),
            sizeof(animation_id));
        if (!WasmEdge_ResultOK(r))
        {
            mir::log_error("host_miracle_queue_custom_animation: failed to write animation_id");
            returns[0] = WasmEdge_ValueGenI32(-1);
            return WasmEdge_Result_Success;
        }
    }

    returns[0] = WasmEdge_ValueGenI32(result);
    return WasmEdge_Result_Success;
}

WasmEdge_Result host_miracle_register_window_shader(
    void* data,
    WasmEdge_CallingFrameContext const* frame,
    WasmEdge_Value const* params,
    WasmEdge_Value* returns)
{
    auto const bridge = static_cast<PluginBridge*>(data);
    int32_t const plugin_handle = WasmEdge_ValueGetI32(params[0]);
    int32_t const passes_ptr = WasmEdge_ValueGetI32(params[1]);
    int32_t const num_passes = WasmEdge_ValueGetI32(params[2]);

    auto* memory = get_memory_from_frame(frame, "host_miracle_register_window_shader");
    if (!memory)
        return WasmEdge_Result_Fail;

    auto passes = read_string_array(memory, passes_ptr, num_passes);
    auto const id = bridge->register_window_shader(std::move(passes), static_cast<uint32_t>(plugin_handle));
    returns[0] = WasmEdge_ValueGenI32(static_cast<int32_t>(id));
    return WasmEdge_Result_Success;
}

WasmEdge_Result host_miracle_set_screen_shader(
    void* data,
    WasmEdge_CallingFrameContext const* frame,
    WasmEdge_Value const* params,
    WasmEdge_Value* returns)
{
    auto const bridge = static_cast<PluginBridge*>(data);
    int32_t const plugin_handle = WasmEdge_ValueGetI32(params[0]);
    int32_t const passes_ptr = WasmEdge_ValueGetI32(params[1]);
    int32_t const num_passes = WasmEdge_ValueGetI32(params[2]);

    std::optional<std::vector<std::string>> passes;
    if (num_passes > 0)
    {
        auto* memory = get_memory_from_frame(frame, "host_miracle_set_screen_shader");
        if (!memory)
            return WasmEdge_Result_Fail;

        passes = read_string_array(memory, passes_ptr, num_passes);
    }

    returns[0] = WasmEdge_ValueGenI32(
        bridge->set_screen_shader(static_cast<uint32_t>(plugin_handle), std::move(passes)));
    return WasmEdge_Result_Success;
}

// Read a single UTF-8 string of `len` bytes at `ptr` from WASM memory.
std::string read_string(WasmEdge_MemoryInstanceContext* memory, int32_t ptr, int32_t len)
{
    if (len <= 0)
        return {};
    uint8_t* mem_base = WasmEdge_MemoryInstanceGetPointer(memory, 0, 0);
    return std::string(reinterpret_cast<char const*>(mem_base + ptr), static_cast<size_t>(len));
}

WasmEdge_Result host_miracle_plugin_register_namespace(
    void* data,
    WasmEdge_CallingFrameContext const* frame,
    WasmEdge_Value const* params,
    WasmEdge_Value* returns)
{
    auto const bridge = static_cast<PluginBridge*>(data);
    int32_t const plugin_handle = WasmEdge_ValueGetI32(params[0]);
    int32_t const ns_ptr = WasmEdge_ValueGetI32(params[1]);
    int32_t const ns_len = WasmEdge_ValueGetI32(params[2]);

    auto* memory = get_memory_from_frame(frame, "host_miracle_plugin_register_namespace");
    if (!memory)
        return WasmEdge_Result_Fail;

    auto ns = read_string(memory, ns_ptr, ns_len);
    returns[0] = WasmEdge_ValueGenI32(
        bridge->register_plugin_namespace(static_cast<uint32_t>(plugin_handle), std::move(ns)));
    return WasmEdge_Result_Success;
}

WasmEdge_Result host_miracle_plugin_publish_event(
    void* data,
    WasmEdge_CallingFrameContext const* frame,
    WasmEdge_Value const* params,
    WasmEdge_Value* returns)
{
    auto const bridge = static_cast<PluginBridge*>(data);
    int32_t const plugin_handle = WasmEdge_ValueGetI32(params[0]);
    int32_t const payload_ptr = WasmEdge_ValueGetI32(params[1]);
    int32_t const payload_len = WasmEdge_ValueGetI32(params[2]);

    auto* memory = get_memory_from_frame(frame, "host_miracle_plugin_publish_event");
    if (!memory)
        return WasmEdge_Result_Fail;

    auto payload = read_string(memory, payload_ptr, payload_len);
    returns[0] = WasmEdge_ValueGenI32(
        bridge->publish_plugin_event(static_cast<uint32_t>(plugin_handle), std::move(payload)));
    return WasmEdge_Result_Success;
}

// Helper to add a host function to a module
void add_host_function(
    WasmEdge_ModuleInstanceContext* module,
    char const* name,
    WasmEdge_FunctionTypeContext* func_type,
    WasmEdge_HostFunc_t func,
    void* data)
{
    auto const func_name = WasmEdge_StringCreateByCString(name);
    auto* func_instance = WasmEdge_FunctionInstanceCreate(func_type, func, data, 0);
    WasmEdge_ModuleInstanceAddFunction(module, func_name, func_instance);
    WasmEdge_StringDelete(func_name);
    WasmEdge_FunctionTypeDelete(func_type);
}
}

PluginManagerImpl::Self::Self(std::unique_ptr<PluginBridge> bridge) :
    bridge(std::move(bridge)),
    configure_context(create_configure_context()),
    store_context(WasmEdge_StoreCreate()),
    loader_context(WasmEdge_LoaderCreate(configure_context.get())),
    validator_context(WasmEdge_ValidatorCreate(configure_context.get())),
    executor_context(WasmEdge_ExecutorCreate(configure_context.get(), nullptr))
{
    // Initialize and register WASI module
    auto* wasi_module = WasmEdge_ModuleInstanceCreateWASI(nullptr, 0, nullptr, 0, nullptr, 0);
    if (wasi_module)
    {
        // Log the WASI module name to verify it's correct
        auto const wasi_name = WasmEdge_ModuleInstanceGetModuleName(wasi_module);
        char wasi_name_buf[256];
        auto const wasi_name_len = WasmEdge_StringCopy(wasi_name, wasi_name_buf, sizeof(wasi_name_buf));
        mir::log_info("WASI module name: %.*s", static_cast<int>(wasi_name_len), wasi_name_buf);

        auto const r = WasmEdge_ExecutorRegisterImport(executor_context.get(), store_context.get(), wasi_module);
        if (!WasmEdge_ResultOK(r))
        {
            mir::log_error("Failed to register WASI module: %s", WasmEdge_ResultGetMessage(r));
            WasmEdge_ModuleInstanceDelete(wasi_module);
        }
        else
        {
            wasi_module_instance.reset(wasi_module);
            mir::log_info("WASI module registered successfully");
        }
    }
    else
    {
        mir::log_error("Failed to create WASI module instance");
    }

    create_host_module();
}

PluginManagerImpl::Self::~Self() = default;

PluginManagerImpl::~PluginManagerImpl() = default;

void PluginManagerImpl::initialize(std::unique_ptr<PluginBridge> bridge)
{
    self = std::make_unique<Self>(std::move(bridge));
    self->host_fn_data.manager = this;
}

void PluginManagerImpl::Self::create_host_module()
{
    // Create the "env" module which is the standard import module name for C/C++ compiled WASM
    auto const module_name = WasmEdge_StringCreateByCString("env");
    auto* module = WasmEdge_ModuleInstanceCreate(module_name);
    WasmEdge_StringDelete(module_name);

    if (!module)
    {
        mir::log_error("Failed to create host module");
        return;
    }

    // Define WasmEdge value types
    WasmEdge_ValType const i32 = WasmEdge_ValTypeGenI32();
    WasmEdge_ValType const i64 = WasmEdge_ValTypeGenI64();

    add_host_function(module, "miracle_window_info_get_application",
        create_func_type({ i64, i32, i32 }, { i64 }),
        host_miracle_window_info_get_application, bridge.get());

    add_host_function(module, "miracle_num_outputs",
        create_func_type({}, { i32 }),
        host_miracle_num_outputs, bridge.get());

    add_host_function(module, "miracle_get_output_at",
        create_func_type({ i32, i32, i32, i32 }, { i32 }),
        host_miracle_get_output_at, bridge.get());

    add_host_function(module, "miracle_window_info_get_workspace",
        create_func_type({ i64, i32, i32, i32 }, { i32 }),
        host_miracle_window_info_get_workspace, bridge.get());

    add_host_function(module, "miracle_window_info_get_container",
        create_func_type({ i64, i32 }, { i32 }),
        host_miracle_window_info_get_container, bridge.get());

    add_host_function(module, "miracle_workspace_get_output",
        create_func_type({ i64, i32, i32, i32 }, { i32 }),
        host_miracle_workspace_get_output, bridge.get());

    add_host_function(module, "miracle_workspace_get_tree",
        create_func_type({ i64, i32 }, { i32 }),
        host_miracle_workspace_get_tree, bridge.get());

    add_host_function(module, "miracle_container_get_child_at",
        create_func_type({ i64, i32, i32 }, { i32 }),
        host_miracle_container_get_child_at, bridge.get());

    add_host_function(module, "miracle_container_get_parent",
        create_func_type({ i64, i32 }, { i32 }),
        host_miracle_container_get_parent, bridge.get());

    add_host_function(module, "miracle_container_get_window",
        create_func_type({ i64, i32, i32, i32 }, { i32 }),
        host_miracle_container_get_window, bridge.get());

    add_host_function(module, "miracle_output_get_workspace",
        create_func_type({ i64, i32, i32, i32, i32 }, { i32 }),
        host_miracle_output_get_workspace, bridge.get());

    add_host_function(module, "miracle_request_workspace",
        create_func_type({ i32, i32, i32, i32, i32, i32, i32, i32 }, { i32 }),
        host_miracle_request_workspace, bridge.get());

    add_host_function(module, "miracle_get_active_workspace",
        create_func_type({ i32, i32, i32 }, { i32 }),
        host_miracle_get_active_workspace, bridge.get());

    add_host_function(module, "miracle_num_managed_windows",
        create_func_type({ i32 }, { i32 }),
        host_miracle_num_managed_windows, bridge.get());

    add_host_function(module, "miracle_get_managed_window_at",
        create_func_type({ i32, i32, i32, i32, i32 }, { i32 }),
        host_miracle_get_managed_window_at, bridge.get());

    add_host_function(module, "miracle_window_set_state",
        create_func_type({ i64, i32 }, { i32 }),
        host_miracle_window_set_state, bridge.get());

    add_host_function(module, "miracle_window_set_workspace",
        create_func_type({ i64, i64 }, { i32 }),
        host_miracle_window_set_workspace, bridge.get());

    add_host_function(module, "miracle_window_set_rectangle",
        create_func_type({ i64, i32, i32, i32, i32, i32 }, { i32 }),
        host_miracle_window_set_rectangle, bridge.get());

    add_host_function(module, "miracle_window_set_transform",
        create_func_type({ i64, i32 }, { i32 }),
        host_miracle_window_set_transform, bridge.get());

    add_host_function(module, "miracle_window_set_alpha",
        create_func_type({ i64, i32 }, { i32 }),
        host_miracle_window_set_alpha, bridge.get());

    add_host_function(module, "miracle_window_request_focus",
        create_func_type({ i64 }, { i32 }),
        host_miracle_window_request_focus, bridge.get());
    add_host_function(module, "miracle_window_set_shader_id",
        create_func_type({ i64, i32 }, { i32 }),
        host_miracle_window_set_shader_id, bridge.get());
    add_host_function(module, "miracle_window_set_movable",
        create_func_type({ i64, i32 }, { i32 }),
        host_miracle_window_set_movable, bridge.get());

    add_host_function(module, "miracle_get_plugin_userdata",
        create_func_type({ i32, i32, i32 }, { i32 }),
        host_miracle_get_plugin_userdata, bridge.get());

    host_fn_data.bridge = bridge.get();
    add_host_function(module, "miracle_queue_custom_animation",
        create_func_type({ i32, i32, i32 }, { i32 }),
        host_miracle_queue_custom_animation, &host_fn_data);

    add_host_function(module, "miracle_window_set_geometry_shader_id",
        create_func_type({ i64, i32 }, { i32 }),
        host_miracle_window_set_geometry_shader_id, bridge.get());

    add_host_function(module, "miracle_window_set_shader_uniform",
        create_func_type({ i64, i32, i32, i32, i32 }, { i32 }),
        host_miracle_window_set_shader_uniform, bridge.get());

    add_host_function(module, "miracle_window_clear_shader_uniform",
        create_func_type({ i64, i32, i32 }, { i32 }),
        host_miracle_window_clear_shader_uniform, bridge.get());

    add_host_function(module, "miracle_cancel_custom_animation",
        create_func_type({ i32, i32 }, { i32 }),
        host_miracle_cancel_custom_animation, bridge.get());

    add_host_function(module, "miracle_register_window_geometry_shader",
        create_func_type({ i32, i32, i32 }, { i32 }),
        host_miracle_register_window_geometry_shader, bridge.get());

    add_host_function(module, "miracle_register_window_shader",
        create_func_type({ i32, i32, i32 }, { i32 }),
        host_miracle_register_window_shader, bridge.get());

    add_host_function(module, "miracle_set_screen_shader",
        create_func_type({ i32, i32, i32 }, { i32 }),
        host_miracle_set_screen_shader, bridge.get());

    add_host_function(module, "miracle_plugin_register_namespace",
        create_func_type({ i32, i32, i32 }, { i32 }),
        host_miracle_plugin_register_namespace, bridge.get());

    add_host_function(module, "miracle_plugin_publish_event",
        create_func_type({ i32, i32, i32 }, { i32 }),
        host_miracle_plugin_publish_event, bridge.get());

    // Register the host module with the executor
    auto const r = WasmEdge_ExecutorRegisterImport(executor_context.get(), store_context.get(), module);
    if (!WasmEdge_ResultOK(r))
    {
        mir::log_error("Failed to register host module: %s", WasmEdge_ResultGetMessage(r));
        WasmEdge_ModuleInstanceDelete(module);
        return;
    }

    host_module.reset(module);
    mir::log_info("Host module 'env' registered with %d functions", 26);
}

PluginLoadResult PluginManagerImpl::load_wasm_module(std::string const& path, std::string const& userdata_json)
{
    std::lock_guard lock(mutex_);
    auto const erased = std::erase_if(self->loaded_modules, [&path](auto const& module)
    {
        return module.name == path;
    });
    if (erased > 0)
        mir::log_info("Module with name %s was already loaded, unloading previous instance.", path.c_str());

    // First, load the module.
    WasmEdge_ASTModuleContext* ast_module_context = nullptr;
    WasmEdge_Result r = WasmEdge_LoaderParseFromFile(self->loader_context.get(), &ast_module_context, path.c_str());
    if (!WasmEdge_ResultOK(r))
    {
        mir::log_error("Unable to parse wasm module from file %s: %s", path.c_str(), WasmEdge_ResultGetMessage(r));
        return PluginLoadResult {
            .success = false,
            .error = "Failed to parse wasm module."
        };
    }

    // Next, we validate the module.
    r = WasmEdge_ValidatorValidate(self->validator_context.get(), ast_module_context);
    if (!WasmEdge_ResultOK(r))
    {
        mir::log_error("Unable to validate wasm module from file %s: %s", path.c_str(), WasmEdge_ResultGetMessage(r));
        return PluginLoadResult {
            .success = false,
            .error = "Failed to validate wasm module."
        };
    }

    // Next, let's register the module context into the store by its name.
    auto const module_name = WasmEdge_StringCreateByCString(path.c_str());
    WasmEdge_ModuleInstanceContext* module_context = nullptr;
    r = WasmEdge_ExecutorRegister(self->executor_context.get(), &module_context, self->store_context.get(), ast_module_context, module_name);
    WasmEdge_StringDelete(module_name);
    if (!WasmEdge_ResultOK(r))
    {
        mir::log_error("Unable to register wasm module from file %s: %s", path.c_str(), WasmEdge_ResultGetMessage(r));
        return PluginLoadResult {
            .success = false,
            .error = "Failed to register wasm module."
        };
    }

    // Assign handle before init so we can pass it to the plugin.
    auto const handle = self->next_plugin_handle++;

    // Store userdata so the plugin can retrieve it via the host function.
    if (!userdata_json.empty())
        self->bridge->set_plugin_userdata(handle, userdata_json);

    // Call the module's init function if it exists.
    auto const init_func_name = WasmEdge_StringCreateByCString("init");
    auto const init_func_context = WasmEdge_ModuleInstanceFindFunction(module_context, init_func_name);
    WasmEdge_StringDelete(init_func_name);
    if (init_func_context != nullptr)
    {
        WasmEdge_Value init_params[1];
        init_params[0] = WasmEdge_ValueGenI32(static_cast<int32_t>(handle));
        r = WasmEdge_ExecutorInvoke(self->executor_context.get(), init_func_context, init_params, 1, nullptr, 0);
        if (!WasmEdge_ResultOK(r))
        {
            mir::log_error("Failed to invoke 'init' function in module %s: %s", path.c_str(), WasmEdge_ResultGetMessage(r));
            return PluginLoadResult {
                .success = false,
                .error = "Failed to invoke 'init' function."
            };
        }
    }

    // Store the plugin for later. Function resolution happens at call time.
    self->loaded_modules.push_back(Self::ModuleInstance {
        Self::ModuleInstancePtr { module_context },
        handle,
        path });

    return PluginLoadResult {
        .success = true,
        .handle = handle
    };
}

bool PluginManagerImpl::unload_wasm_module(PluginHandle handle)
{
    std::lock_guard lock(mutex_);
    auto const erased = std::erase_if(self->loaded_modules, [handle](auto const& module)
    {
        return module.handle == handle;
    });
    if (erased > 0)
        self->bridge->on_plugin_unloaded(handle);
    return erased > 0;
}

void PluginManagerImpl::unload_all()
{
    std::lock_guard lock(mutex_);
    for (auto const& module : self->loaded_modules)
        self->bridge->on_plugin_unloaded(module.handle);
    self->loaded_modules.clear();
}

std::optional<miracle_plugin_animation_frame_result_t> PluginManagerImpl::animate(
    AnimationData const& data,
    float runtime_seconds,
    miracle_plugin_animation_frame_result_t const& builtin)
{
    std::lock_guard lock(mutex_);
    if (self->loaded_modules.empty())
        return std::nullopt;

    miracle_plugin_animation_frame_data_t frame_data;
    frame_data.type = from_animateable_event(data.event);
    frame_data.runtime_seconds = runtime_seconds;
    frame_data.origin[0] = static_cast<float>(data.area_start.top_left.x.as_int());
    frame_data.origin[1] = static_cast<float>(data.area_start.top_left.y.as_int());
    frame_data.origin[2] = static_cast<float>(data.area_start.size.width.as_value());
    frame_data.origin[3] = static_cast<float>(data.area_start.size.height.as_value());
    frame_data.destination[0] = static_cast<float>(data.area_end.top_left.x.as_int());
    frame_data.destination[1] = static_cast<float>(data.area_end.top_left.y.as_int());
    frame_data.destination[2] = static_cast<float>(data.area_end.size.width.as_value());
    frame_data.destination[3] = static_cast<float>(data.area_end.size.height.as_value());
    frame_data.opacity_start = data.opacity_start;
    frame_data.opacity_end = data.opacity_end;
    if (data.window_info.has_value())
    {
        frame_data.has_window_info = 1;
        frame_data.window_info = data.window_info.value();
        if (data.window_name.has_value())
        {
            auto const& n = data.window_name.value();
            std::strncpy(frame_data.window_name, n.c_str(), sizeof(frame_data.window_name) - 1);
            frame_data.window_name[sizeof(frame_data.window_name) - 1] = '\0';
        }
        else
        {
            frame_data.window_name[0] = '\0';
        }
    }
    else
    {
        frame_data.has_window_info = 0;
        frame_data.window_name[0] = '\0';
    }
    if (data.workspace.has_value())
    {
        frame_data.has_workspace = 1;
        frame_data.workspace = data.workspace.value();
        if (data.workspace_name.has_value())
        {
            auto const& n = data.workspace_name.value();
            std::strncpy(frame_data.workspace_name, n.c_str(), sizeof(frame_data.workspace_name) - 1);
            frame_data.workspace_name[sizeof(frame_data.workspace_name) - 1] = '\0';
        }
        else
        {
            frame_data.workspace_name[0] = '\0';
        }
    }
    else
    {
        frame_data.has_workspace = 0;
        frame_data.workspace_name[0] = '\0';
    }
    frame_data.has_builtin = 1;
    frame_data.builtin = builtin;

    for (auto const& target_module : self->loaded_modules)
    {
        // Get the memory context from the module instance
        auto const memory_name = WasmEdge_StringCreateByCString("memory");
        auto const memory_context = WasmEdge_ModuleInstanceFindMemory(target_module.module_context.get(), memory_name);
        WasmEdge_StringDelete(memory_name);

        if (memory_context == nullptr)
        {
            mir::log_error("Memory not found in module.");
            continue;
        }

        // Allocate memory for the structs in WASM linear memory
        uint32_t constexpr result_ptr = 8;
        uint32_t constexpr frame_data_ptr = (sizeof(miracle_plugin_animation_frame_result_t) + 7u) & ~7u;

        // Write frame_data to WASM memory
        uint8_t frame_data_buffer[sizeof(miracle_plugin_animation_frame_data_t)];
        std::memcpy(frame_data_buffer, &frame_data, sizeof(frame_data));
        auto r = WasmEdge_MemoryInstanceSetData(
            memory_context,
            frame_data_buffer,
            frame_data_ptr,
            sizeof(frame_data_buffer));
        if (!WasmEdge_ResultOK(r))
        {
            mir::log_error("Failed to write frame_data to WASM memory: %s", WasmEdge_ResultGetMessage(r));
            continue;
        }

        // Prepare the parameters
        // param[0]: pointer to frame_data
        // param[1]: pointer to result location
        WasmEdge_Value params[2];
        params[0] = WasmEdge_ValueGenI32(frame_data_ptr);
        params[1] = WasmEdge_ValueGenI32(result_ptr);

        // Call the function
        auto const func_name = WasmEdge_StringCreateByCString("animate");
        auto const func_context = WasmEdge_ModuleInstanceFindFunction(target_module.module_context.get(), func_name);
        WasmEdge_StringDelete(func_name);

        if (func_context == nullptr)
        {
            mir::log_error("Function '%s' not found in module.", "animate");
            continue;
        }

        WasmEdge_Value returns[1];
        r = WasmEdge_ExecutorInvoke(
            self->executor_context.get(),
            func_context,
            params,
            2,
            returns,
            1);

        if (!WasmEdge_ResultOK(r))
        {
            mir::log_error("Failed to invoke 'animate' function: %s", WasmEdge_ResultGetMessage(r));
            continue;
        }

        auto const animate_result = WasmEdge_ValueGetI32(returns[0]);
        if (animate_result == 0)
            continue;

        // Read the result from WASM memory
        miracle_plugin_animation_frame_result_t result;
        r = WasmEdge_MemoryInstanceGetData(memory_context, reinterpret_cast<uint8_t*>(&result), result_ptr, sizeof(result));
        if (!WasmEdge_ResultOK(r))
        {
            mir::log_error("Failed to read result from WASM memory: %s", WasmEdge_ResultGetMessage(r));
            continue;
        }

        return result;
    }

    return std::nullopt;
}

void PluginManagerImpl::custom_animate(PluginHandle plugin_handle, uint32_t animation_id, float dt, float elapsed_seconds)
{
    std::lock_guard lock(mutex_);
    for (auto const& target_module : self->loaded_modules)
    {
        if (target_module.handle != plugin_handle)
            continue;

        auto const memory_name = WasmEdge_StringCreateByCString("memory");
        auto const memory_context = WasmEdge_ModuleInstanceFindMemory(target_module.module_context.get(), memory_name);
        WasmEdge_StringDelete(memory_name);

        if (memory_context == nullptr)
        {
            mir::log_error("custom_animate: memory not found in module.");
            return;
        }

        // Reuse the same fixed offsets as animate().
        uint32_t constexpr frame_data_ptr = sizeof(miracle_plugin_animation_frame_result_t);

        struct CustomAnimationFrameData
        {
            uint32_t animation_id;
            float dt;
            float elapsed_seconds;
        };
        CustomAnimationFrameData frame_data { animation_id, dt, elapsed_seconds };
        auto r = WasmEdge_MemoryInstanceSetData(
            memory_context,
            reinterpret_cast<uint8_t*>(&frame_data),
            frame_data_ptr,
            sizeof(frame_data));
        if (!WasmEdge_ResultOK(r))
        {
            mir::log_error("custom_animate: failed to write frame data: %s", WasmEdge_ResultGetMessage(r));
            return;
        }

        WasmEdge_Value params[1];
        params[0] = WasmEdge_ValueGenI32(frame_data_ptr);

        auto const func_name = WasmEdge_StringCreateByCString("custom_animate");
        auto const func_context = WasmEdge_ModuleInstanceFindFunction(target_module.module_context.get(), func_name);
        WasmEdge_StringDelete(func_name);

        if (func_context == nullptr)
        {
            mir::log_error("custom_animate: 'custom_animate' export not found in plugin.");
            return;
        }

        // Keep a return slot for ABI compatibility with existing compiled plugins,
        // but discard the value — the host controls removal via elapsed time.
        WasmEdge_Value returns[1];
        r = WasmEdge_ExecutorInvoke(
            self->executor_context.get(),
            func_context,
            params,
            1,
            returns,
            1);

        if (!WasmEdge_ResultOK(r))
        {
            mir::log_error("custom_animate: invocation failed: %s", WasmEdge_ResultGetMessage(r));
        }

        return;
    }

    mir::log_warning("custom_animate: no plugin found with handle %u", plugin_handle);
}

std::optional<PluginWindowPlacement> PluginManagerImpl::place_new_window(
    miral::ApplicationInfo const& app_info,
    miral::WindowSpecification const& spec,
    uint64_t window_id)
{
    std::lock_guard lock(mutex_);
    auto const bridge_handle = self->bridge->new_window_info(app_info, spec, window_id);
    auto const window_info_t = bridge_handle.get();
    for (auto const& module : self->loaded_modules)
    {
        // Get the memory context from the module instance
        auto const memory_name = WasmEdge_StringCreateByCString("memory");
        auto const memory_context = WasmEdge_ModuleInstanceFindMemory(module.module_context.get(), memory_name);
        WasmEdge_StringDelete(memory_name);

        if (memory_context == nullptr)
        {
            mir::log_error("Memory not found in module.");
            continue;
        }

        // Allocate memory for the structs in WASM linear memory
        uint32_t constexpr result_ptr = 8;
        uint32_t constexpr window_info_ptr = sizeof(miracle_window_info_t);

        // Write window_info to WASM memory
        uint8_t window_info_buffer[sizeof(miracle_window_info_t)];
        std::memcpy(window_info_buffer, &window_info_t, sizeof(window_info_t));
        auto r = WasmEdge_MemoryInstanceSetData(
            memory_context,
            window_info_buffer,
            window_info_ptr,
            sizeof(window_info_buffer));
        if (!WasmEdge_ResultOK(r))
        {
            mir::log_error("Failed to write window_info to WASM memory: %s", WasmEdge_ResultGetMessage(r));
            continue;
        }

        // Write window name to WASM memory
        auto const window_name = spec.name().value_or("");
        uint32_t const name_ptr = window_info_ptr + sizeof(miracle_window_info_t);
        uint32_t const name_len = static_cast<uint32_t>(window_name.size());
        if (name_len > 0)
        {
            r = WasmEdge_MemoryInstanceSetData(
                memory_context,
                reinterpret_cast<uint8_t const*>(window_name.data()),
                name_ptr,
                name_len);
            if (!WasmEdge_ResultOK(r))
            {
                mir::log_error("Failed to write window name to WASM memory: %s", WasmEdge_ResultGetMessage(r));
                continue;
            }
        }

        // Prepare the parameters
        // param[0]: pointer to window_info
        // param[1]: pointer to result location
        // param[2]: pointer to window name
        // param[3]: length of window name
        WasmEdge_Value params[4];
        params[0] = WasmEdge_ValueGenI32(window_info_ptr);
        params[1] = WasmEdge_ValueGenI32(result_ptr);
        params[2] = WasmEdge_ValueGenI32(name_ptr);
        params[3] = WasmEdge_ValueGenI32(name_len);

        // Call the function
        auto const func_name = WasmEdge_StringCreateByCString("place_new_window");
        auto const func_context = WasmEdge_ModuleInstanceFindFunction(module.module_context.get(), func_name);
        WasmEdge_StringDelete(func_name);

        if (func_context == nullptr)
        {
            mir::log_error("Function 'place_new_window' not found in module.");
            continue;
        }

        WasmEdge_Value returns[1];
        r = WasmEdge_ExecutorInvoke(
            self->executor_context.get(),
            func_context,
            params,
            4,
            returns,
            1);

        if (!WasmEdge_ResultOK(r))
        {
            mir::log_error("Failed to invoke 'place_new_window' function: %s", WasmEdge_ResultGetMessage(r));
            continue;
        }

        auto const placement_result = WasmEdge_ValueGetI32(returns[0]);
        if (placement_result == 0)
        {
            mir::log_info("Plugin did not handle 'place_new_window' call (returned 0).");
            continue;
        }

        // Read the result from WASM memory
        miracle_placement_t result;
        r = WasmEdge_MemoryInstanceGetData(memory_context, reinterpret_cast<uint8_t*>(&result), result_ptr, sizeof(result));
        if (!WasmEdge_ResultOK(r))
        {
            mir::log_error("Failed to read result from WASM memory: %s", WasmEdge_ResultGetMessage(r));
            continue;
        }

        return from_c(result, module.handle);
    }

    return std::nullopt;
}

void PluginManagerImpl::dispatch_window_event(char const* fn_name, miral::WindowInfo const& window_info)
{
    std::lock_guard lock(mutex_);
    auto const bridge_handle = self->bridge->existing_window_info(window_info);
    auto const window_info_t = bridge_handle.get();
    auto const window_name = window_info.name();
    for (auto const& module : self->loaded_modules)
    {
        auto* memory = find_memory(module.module_context.get(), fn_name);
        if (!memory)
            continue;

        WasmWriter writer(memory, 8);
        auto const window_info_ptr = writer.write(&window_info_t, sizeof(window_info_t), fn_name);
        if (!window_info_ptr)
            continue;
        auto const name_ptr = writer.write_string(window_name, fn_name);
        if (!name_ptr)
            continue;

        WasmEdge_Value params[3];
        params[0] = WasmEdge_ValueGenI32(*window_info_ptr);
        params[1] = WasmEdge_ValueGenI32(*name_ptr);
        params[2] = WasmEdge_ValueGenI32(static_cast<int32_t>(window_name.size()));

        auto const* func = find_function(module.module_context.get(), fn_name);
        if (!func)
            continue;

        invoke(self->executor_context.get(), func, params, 3, nullptr, 0, fn_name);
    }
}

void PluginManagerImpl::window_deleted(miral::WindowInfo const& window_info)
{
    dispatch_window_event("window_deleted", window_info);
}

void PluginManagerImpl::window_focused(miral::WindowInfo const& window_info)
{
    dispatch_window_event("window_focused", window_info);
}

void PluginManagerImpl::window_unfocused(miral::WindowInfo const& window_info)
{
    dispatch_window_event("window_unfocused", window_info);
}

void PluginManagerImpl::dispatch_workspace_event(char const* fn_name, uint32_t id)
{
    std::lock_guard lock(mutex_);
    auto const result = self->bridge->workspace_by_id(id);
    auto const& workspace_t = result.workspace;
    auto const workspace_name = result.name.value_or("");
    for (auto const& module : self->loaded_modules)
    {
        auto* memory = find_memory(module.module_context.get(), fn_name);
        if (!memory)
            continue;

        WasmWriter writer(memory, 8);
        auto const workspace_info_ptr = writer.write(&workspace_t, sizeof(workspace_t), fn_name);
        if (!workspace_info_ptr)
            continue;
        auto const name_ptr = writer.write_string(workspace_name, fn_name);
        if (!name_ptr)
            continue;

        WasmEdge_Value params[3];
        params[0] = WasmEdge_ValueGenI32(*workspace_info_ptr);
        params[1] = WasmEdge_ValueGenI32(*name_ptr);
        params[2] = WasmEdge_ValueGenI32(static_cast<int32_t>(workspace_name.size()));

        auto const* func = find_function(module.module_context.get(), fn_name);
        if (!func)
            continue;

        invoke(self->executor_context.get(), func, params, 3, nullptr, 0, fn_name);
    }
}

void PluginManagerImpl::workspace_created(uint32_t id)
{
    dispatch_workspace_event("workspace_created", id);
}

void PluginManagerImpl::workspace_removed(uint32_t id)
{
    dispatch_workspace_event("workspace_removed", id);
}

void PluginManagerImpl::workspace_focused(std::optional<uint32_t> previous_id, uint32_t current_id)
{
    std::lock_guard lock(mutex_);
    auto const result = self->bridge->workspace_by_id(current_id);
    auto const& workspace_t = result.workspace;
    auto const& workspace_name = result.name.value_or("");
    for (auto const& module : self->loaded_modules)
    {
        auto const memory_name = WasmEdge_StringCreateByCString("memory");
        auto const memory_context = WasmEdge_ModuleInstanceFindMemory(module.module_context.get(), memory_name);
        WasmEdge_StringDelete(memory_name);

        if (memory_context == nullptr)
        {
            mir::log_error("Memory not found in module.");
            continue;
        }

        uint32_t constexpr workspace_info_ptr = 8;

        uint8_t workspace_info_buffer[sizeof(miracle_workspace_t)];
        std::memcpy(workspace_info_buffer, &workspace_t, sizeof(workspace_t));
        auto r = WasmEdge_MemoryInstanceSetData(
            memory_context,
            workspace_info_buffer,
            workspace_info_ptr,
            sizeof(workspace_info_buffer));
        if (!WasmEdge_ResultOK(r))
        {
            mir::log_error("Failed to write workspace_info to WASM memory: %s", WasmEdge_ResultGetMessage(r));
            continue;
        }

        uint32_t const name_ptr = workspace_info_ptr + sizeof(miracle_workspace_t);
        uint32_t const name_len = static_cast<uint32_t>(workspace_name.size());
        if (name_len > 0)
        {
            r = WasmEdge_MemoryInstanceSetData(
                memory_context,
                reinterpret_cast<uint8_t const*>(workspace_name.data()),
                name_ptr,
                name_len);
            if (!WasmEdge_ResultOK(r))
            {
                mir::log_error("Failed to write workspace name to WASM memory: %s", WasmEdge_ResultGetMessage(r));
                continue;
            }
        }

        int32_t const has_previous = previous_id.has_value() ? 1 : 0;
        int64_t const previous_id_val = static_cast<int64_t>(previous_id.value_or(0));

        WasmEdge_Value params[5];
        params[0] = WasmEdge_ValueGenI32(workspace_info_ptr);
        params[1] = WasmEdge_ValueGenI32(name_ptr);
        params[2] = WasmEdge_ValueGenI32(name_len);
        params[3] = WasmEdge_ValueGenI32(has_previous);
        params[4] = WasmEdge_ValueGenI64(previous_id_val);

        auto const func_name = WasmEdge_StringCreateByCString("workspace_focused");
        auto const func_context = WasmEdge_ModuleInstanceFindFunction(module.module_context.get(), func_name);
        WasmEdge_StringDelete(func_name);

        if (func_context == nullptr)
            continue;

        r = WasmEdge_ExecutorInvoke(
            self->executor_context.get(),
            func_context,
            params,
            5,
            nullptr,
            0);

        if (!WasmEdge_ResultOK(r))
        {
            mir::log_error("Failed to invoke 'workspace_focused' function: %s", WasmEdge_ResultGetMessage(r));
            continue;
        }
    }
}

void PluginManagerImpl::workspace_area_changed(uint32_t id)
{
    std::lock_guard lock(mutex_);
    auto const result = self->bridge->workspace_by_id(id);
    auto const& workspace_t = result.workspace;
    auto const& workspace_name = result.name.value_or("");
    for (auto const& module : self->loaded_modules)
    {
        auto const memory_name = WasmEdge_StringCreateByCString("memory");
        auto const memory_context = WasmEdge_ModuleInstanceFindMemory(module.module_context.get(), memory_name);
        WasmEdge_StringDelete(memory_name);

        if (memory_context == nullptr)
        {
            mir::log_error("Memory not found in module.");
            continue;
        }

        uint32_t constexpr workspace_info_ptr = 8;

        uint8_t workspace_info_buffer[sizeof(miracle_workspace_t)];
        std::memcpy(workspace_info_buffer, &workspace_t, sizeof(workspace_t));
        auto r = WasmEdge_MemoryInstanceSetData(
            memory_context,
            workspace_info_buffer,
            workspace_info_ptr,
            sizeof(workspace_info_buffer));
        if (!WasmEdge_ResultOK(r))
        {
            mir::log_error("Failed to write workspace_info to WASM memory: %s", WasmEdge_ResultGetMessage(r));
            continue;
        }

        uint32_t const name_ptr = workspace_info_ptr + sizeof(miracle_workspace_t);
        uint32_t const name_len = static_cast<uint32_t>(workspace_name.size());
        if (name_len > 0)
        {
            r = WasmEdge_MemoryInstanceSetData(
                memory_context,
                reinterpret_cast<uint8_t const*>(workspace_name.data()),
                name_ptr,
                name_len);
            if (!WasmEdge_ResultOK(r))
            {
                mir::log_error("Failed to write workspace name to WASM memory: %s", WasmEdge_ResultGetMessage(r));
                continue;
            }
        }

        WasmEdge_Value params[3];
        params[0] = WasmEdge_ValueGenI32(workspace_info_ptr);
        params[1] = WasmEdge_ValueGenI32(name_ptr);
        params[2] = WasmEdge_ValueGenI32(name_len);

        auto const func_name = WasmEdge_StringCreateByCString("workspace_area_changed");
        auto const func_context = WasmEdge_ModuleInstanceFindFunction(module.module_context.get(), func_name);
        WasmEdge_StringDelete(func_name);

        if (func_context == nullptr)
            continue;

        r = WasmEdge_ExecutorInvoke(
            self->executor_context.get(),
            func_context,
            params,
            3,
            nullptr,
            0);

        if (!WasmEdge_ResultOK(r))
        {
            mir::log_error("Failed to invoke 'workspace_area_changed' function: %s", WasmEdge_ResultGetMessage(r));
            continue;
        }
    }
}

void PluginManagerImpl::window_workspace_changed(miral::WindowInfo const& window_info, uint32_t workspace_id)
{
    std::lock_guard lock(mutex_);
    auto const bridge_window = self->bridge->existing_window_info(window_info);
    auto const window_info_t = bridge_window.get();
    auto const workspace_result = self->bridge->workspace_by_id(workspace_id);
    auto const& workspace_t = workspace_result.workspace;
    auto const& workspace_name = workspace_result.name.value_or("");
    auto const& window_name = window_info.name();

    for (auto const& module : self->loaded_modules)
    {
        auto const memory_name = WasmEdge_StringCreateByCString("memory");
        auto const memory_context = WasmEdge_ModuleInstanceFindMemory(module.module_context.get(), memory_name);
        WasmEdge_StringDelete(memory_name);

        if (memory_context == nullptr)
        {
            mir::log_error("Memory not found in module.");
            continue;
        }

        uint32_t constexpr window_info_ptr = 8;

        uint8_t window_info_buffer[sizeof(miracle_window_info_t)];
        std::memcpy(window_info_buffer, &window_info_t, sizeof(window_info_t));
        auto r = WasmEdge_MemoryInstanceSetData(
            memory_context,
            window_info_buffer,
            window_info_ptr,
            sizeof(window_info_buffer));
        if (!WasmEdge_ResultOK(r))
        {
            mir::log_error("Failed to write window_info to WASM memory: %s", WasmEdge_ResultGetMessage(r));
            continue;
        }

        uint32_t const window_name_ptr = window_info_ptr + sizeof(miracle_window_info_t);
        uint32_t const window_name_len = static_cast<uint32_t>(window_name.size());
        if (window_name_len > 0)
        {
            r = WasmEdge_MemoryInstanceSetData(
                memory_context,
                reinterpret_cast<uint8_t const*>(window_name.data()),
                window_name_ptr,
                window_name_len);
            if (!WasmEdge_ResultOK(r))
            {
                mir::log_error("Failed to write window name to WASM memory: %s", WasmEdge_ResultGetMessage(r));
                continue;
            }
        }

        uint32_t const workspace_info_ptr = window_name_ptr + window_name_len;

        uint8_t workspace_info_buffer[sizeof(miracle_workspace_t)];
        std::memcpy(workspace_info_buffer, &workspace_t, sizeof(workspace_t));
        r = WasmEdge_MemoryInstanceSetData(
            memory_context,
            workspace_info_buffer,
            workspace_info_ptr,
            sizeof(workspace_info_buffer));
        if (!WasmEdge_ResultOK(r))
        {
            mir::log_error("Failed to write workspace_info to WASM memory: %s", WasmEdge_ResultGetMessage(r));
            continue;
        }

        uint32_t const workspace_name_ptr = workspace_info_ptr + sizeof(miracle_workspace_t);
        uint32_t const workspace_name_len = static_cast<uint32_t>(workspace_name.size());
        if (workspace_name_len > 0)
        {
            r = WasmEdge_MemoryInstanceSetData(
                memory_context,
                reinterpret_cast<uint8_t const*>(workspace_name.data()),
                workspace_name_ptr,
                workspace_name_len);
            if (!WasmEdge_ResultOK(r))
            {
                mir::log_error("Failed to write workspace name to WASM memory: %s", WasmEdge_ResultGetMessage(r));
                continue;
            }
        }

        WasmEdge_Value params[6];
        params[0] = WasmEdge_ValueGenI32(window_info_ptr);
        params[1] = WasmEdge_ValueGenI32(window_name_ptr);
        params[2] = WasmEdge_ValueGenI32(window_name_len);
        params[3] = WasmEdge_ValueGenI32(workspace_info_ptr);
        params[4] = WasmEdge_ValueGenI32(workspace_name_ptr);
        params[5] = WasmEdge_ValueGenI32(workspace_name_len);

        auto const func_name = WasmEdge_StringCreateByCString("window_workspace_changed");
        auto const func_context = WasmEdge_ModuleInstanceFindFunction(module.module_context.get(), func_name);
        WasmEdge_StringDelete(func_name);

        if (func_context == nullptr)
            continue;

        r = WasmEdge_ExecutorInvoke(
            self->executor_context.get(),
            func_context,
            params,
            6,
            nullptr,
            0);

        if (!WasmEdge_ResultOK(r))
        {
            mir::log_error("Failed to invoke 'window_workspace_changed' function: %s", WasmEdge_ResultGetMessage(r));
            continue;
        }
    }
}

bool PluginManagerImpl::handle_keyboard_event(MirKeyboardEvent const& event)
{
    std::lock_guard lock(mutex_);
    miracle_keyboard_event_t const keyboard_event = {
        .action = static_cast<uint32_t>(miral::toolkit::mir_keyboard_event_action(&event)),
        .keysym = miral::toolkit::mir_keyboard_event_keysym(&event),
        .scan_code = miral::toolkit::mir_keyboard_event_scan_code(&event),
        .modifiers = static_cast<uint32_t>(miral::toolkit::mir_keyboard_event_modifiers(&event)),
    };

    for (auto const& module : self->loaded_modules)
    {
        auto const memory_name = WasmEdge_StringCreateByCString("memory");
        auto const memory_context = WasmEdge_ModuleInstanceFindMemory(module.module_context.get(), memory_name);
        WasmEdge_StringDelete(memory_name);

        if (memory_context == nullptr)
        {
            mir::log_error("Memory not found in module.");
            continue;
        }

        uint32_t constexpr event_ptr = 8;

        uint8_t event_buffer[sizeof(miracle_keyboard_event_t)];
        std::memcpy(event_buffer, &keyboard_event, sizeof(keyboard_event));
        auto r = WasmEdge_MemoryInstanceSetData(
            memory_context,
            event_buffer,
            event_ptr,
            sizeof(event_buffer));
        if (!WasmEdge_ResultOK(r))
        {
            mir::log_error("Failed to write keyboard_event to WASM memory: %s", WasmEdge_ResultGetMessage(r));
            continue;
        }

        WasmEdge_Value params[1];
        params[0] = WasmEdge_ValueGenI32(event_ptr);

        auto const func_name = WasmEdge_StringCreateByCString("handle_keyboard_input");
        auto const func_context = WasmEdge_ModuleInstanceFindFunction(module.module_context.get(), func_name);
        WasmEdge_StringDelete(func_name);

        if (func_context == nullptr)
            continue;

        WasmEdge_Value returns[1];
        r = WasmEdge_ExecutorInvoke(
            self->executor_context.get(),
            func_context,
            params,
            1,
            returns,
            1);

        if (!WasmEdge_ResultOK(r))
        {
            mir::log_error("Failed to invoke 'handle_keyboard_input' function: %s", WasmEdge_ResultGetMessage(r));
            continue;
        }

        if (WasmEdge_ValueGetI32(returns[0]) != 0)
            return true;
    }

    return false;
}

bool PluginManagerImpl::handle_pointer_event(MirPointerEvent const& event)
{
    std::lock_guard lock(mutex_);
    miracle_pointer_event_t const pointer_event = {
        .x = miral::toolkit::mir_pointer_event_axis_value(&event, MirPointerAxis::mir_pointer_axis_x),
        .y = miral::toolkit::mir_pointer_event_axis_value(&event, MirPointerAxis::mir_pointer_axis_y),
        .action = static_cast<uint32_t>(miral::toolkit::mir_pointer_event_action(&event)),
        .modifiers = static_cast<uint32_t>(miral::toolkit::mir_pointer_event_modifiers(&event)),
        .buttons = static_cast<uint32_t>(mir_pointer_event_buttons(&event)),
    };

    for (auto const& module : self->loaded_modules)
    {
        auto const memory_name = WasmEdge_StringCreateByCString("memory");
        auto const memory_context = WasmEdge_ModuleInstanceFindMemory(module.module_context.get(), memory_name);
        WasmEdge_StringDelete(memory_name);

        if (memory_context == nullptr)
        {
            mir::log_error("Memory not found in module.");
            continue;
        }

        uint32_t constexpr event_ptr = 8;

        uint8_t event_buffer[sizeof(miracle_pointer_event_t)];
        std::memcpy(event_buffer, &pointer_event, sizeof(pointer_event));
        auto r = WasmEdge_MemoryInstanceSetData(
            memory_context,
            event_buffer,
            event_ptr,
            sizeof(event_buffer));
        if (!WasmEdge_ResultOK(r))
        {
            mir::log_error("Failed to write pointer_event to WASM memory: %s", WasmEdge_ResultGetMessage(r));
            continue;
        }

        WasmEdge_Value params[1];
        params[0] = WasmEdge_ValueGenI32(event_ptr);

        auto const func_name = WasmEdge_StringCreateByCString("handle_pointer_event");
        auto const func_context = WasmEdge_ModuleInstanceFindFunction(module.module_context.get(), func_name);
        WasmEdge_StringDelete(func_name);

        if (func_context == nullptr)
            continue;

        WasmEdge_Value returns[1];
        r = WasmEdge_ExecutorInvoke(
            self->executor_context.get(),
            func_context,
            params,
            1,
            returns,
            1);

        if (!WasmEdge_ResultOK(r))
        {
            mir::log_error("Failed to invoke 'handle_pointer_event' function: %s", WasmEdge_ResultGetMessage(r));
            continue;
        }

        if (WasmEdge_ValueGetI32(returns[0]) != 0)
            return true;
    }

    return false;
}

miracle::PluginConfigData PluginManagerImpl::configure()
{
    // Accumulate config overrides from all loaded plugins into a single ConfigData,
    // then return it as PluginConfigData. The plugins and includes fields are never set.
    ConfigData accumulated;
    constexpr uint32_t BUF_SIZE = 65536;
    constexpr uint32_t buf_ptr = 8;

    std::lock_guard lock(mutex_);
    for (auto const& module : self->loaded_modules)
    {
        auto const func_name = WasmEdge_StringCreateByCString("configure");
        auto const func_context = WasmEdge_ModuleInstanceFindFunction(module.module_context.get(), func_name);
        WasmEdge_StringDelete(func_name);

        if (func_context == nullptr)
            continue; // configure() is optional — skip plugins that don't implement it

        auto const memory_name = WasmEdge_StringCreateByCString("memory");
        auto const memory_context = WasmEdge_ModuleInstanceFindMemory(module.module_context.get(), memory_name);
        WasmEdge_StringDelete(memory_name);

        if (memory_context == nullptr)
        {
            mir::log_error("Plugin '%s': memory not found, skipping configure()", module.name.c_str());
            continue;
        }

        WasmEdge_Value params[2];
        params[0] = WasmEdge_ValueGenI32(static_cast<int32_t>(buf_ptr));
        params[1] = WasmEdge_ValueGenI32(static_cast<int32_t>(BUF_SIZE));

        WasmEdge_Value returns[1];
        auto r = WasmEdge_ExecutorInvoke(
            self->executor_context.get(),
            func_context,
            params,
            2,
            returns,
            1);

        if (!WasmEdge_ResultOK(r))
        {
            mir::log_error("Failed to invoke 'configure' on plugin '%s': %s",
                module.name.c_str(), WasmEdge_ResultGetMessage(r));
            continue;
        }

        int32_t const bytes_written = WasmEdge_ValueGetI32(returns[0]);
        if (bytes_written == 0)
            continue; // plugin returned no overrides

        if (bytes_written < 0)
        {
            mir::log_error("Plugin '%s' configure() buffer too small (returned %d)", module.name.c_str(), bytes_written);
            continue;
        }

        if (static_cast<uint32_t>(bytes_written) > BUF_SIZE)
        {
            mir::log_error("Plugin '%s' configure() reported %d bytes but buffer is only %u",
                module.name.c_str(), bytes_written, BUF_SIZE);
            continue;
        }

        uint8_t* const mem_base = WasmEdge_MemoryInstanceGetPointer(memory_context, 0, 0);
        std::string const json(reinterpret_cast<char const*>(mem_base + buf_ptr),
            static_cast<size_t>(bytes_written));

        auto [plugin_config, errors] = miracle::load_plugin_config_from_string(json);
        for (auto const& e : errors)
            mir::log_warning("Plugin '%s' configure() parse error: %s", module.name.c_str(), e.message.c_str());

        accumulated = accumulated.merge_with_plugin_config(plugin_config);
    }

    // Copy shared fields from accumulated into PluginConfigData (excludes plugins/includes).
    PluginConfigData result;
    result.primary_modifier = accumulated.primary_modifier;
    result.primary_button = accumulated.primary_button;
    result.custom_key_commands = accumulated.custom_key_commands;
    result.built_in_key_command_overrides = accumulated.built_in_key_command_overrides;
    result.inner_gaps = accumulated.inner_gaps;
    result.outer_gaps = accumulated.outer_gaps;
    result.startup_apps = accumulated.startup_apps;
    result.terminal = accumulated.terminal;
    result.resize_jump = accumulated.resize_jump;
    result.environment_variables = accumulated.environment_variables;
    result.border_config = accumulated.border_config;
    result.animations_enabled = accumulated.animations_enabled;
    result.animation_definitions = accumulated.animation_definitions;
    result.workspace_configs = accumulated.workspace_configs;
    result.move_modifier = accumulated.move_modifier;
    result.drag_and_drop = accumulated.drag_and_drop;
    result.pointer_resize = accumulated.pointer_resize;
    result.mouse_configuration = accumulated.mouse_configuration;
    result.keyboard_configuration = accumulated.keyboard_configuration;
    result.keymap = accumulated.keymap;
    result.hover_click = accumulated.hover_click;
    result.simulated_secondary_click = accumulated.simulated_secondary_click;
    result.output_filter = accumulated.output_filter;
    result.cursor = accumulated.cursor;
    result.slow_keys = accumulated.slow_keys;
    result.sticky_keys = accumulated.sticky_keys;
    result.touchpad = accumulated.touchpad;
    result.magnifier = accumulated.magnifier;
    result.blur = accumulated.blur;
    result.workspace_back_and_forth = accumulated.workspace_back_and_forth;
    result.background_color = accumulated.background_color;
    result.output_disconnect_grace_period_milliseconds = accumulated.output_disconnect_grace_period_milliseconds;
    return result;
}

std::optional<std::string> PluginManagerImpl::handle_plugin_command(
    std::string const& ns, std::string const& payload_json)
{
    std::lock_guard lock(mutex_);

    auto const handle = self->bridge->handle_for_namespace(ns);
    if (!handle)
        return std::nullopt;

    auto const it = std::ranges::find_if(self->loaded_modules, [&](auto const& module)
    {
        return module.handle == *handle;
    });
    if (it == self->loaded_modules.end())
        return std::nullopt;

    // Single shared scratch window: the host writes the request payload at buf_ptr,
    // the plugin reads it, then writes its JSON response back to the same buffer and
    // returns the number of bytes written (or -1 if it does not handle the command).
    // This mirrors the configure() export convention.
    constexpr uint32_t BUF_SIZE = 65536;
    constexpr uint32_t buf_ptr = 8;

    if (payload_json.size() > BUF_SIZE)
    {
        mir::log_error("handle_plugin_command: payload for namespace '%s' too large (%zu > %u)",
            ns.c_str(), payload_json.size(), BUF_SIZE);
        return std::nullopt;
    }

    auto const memory_name = WasmEdge_StringCreateByCString("memory");
    auto const memory_context = WasmEdge_ModuleInstanceFindMemory(it->module_context.get(), memory_name);
    WasmEdge_StringDelete(memory_name);
    if (memory_context == nullptr)
    {
        mir::log_error("handle_plugin_command: memory not found in module '%s'", it->name.c_str());
        return std::nullopt;
    }

    auto const func_name = WasmEdge_StringCreateByCString("handle_plugin_command");
    auto const func_context = WasmEdge_ModuleInstanceFindFunction(it->module_context.get(), func_name);
    WasmEdge_StringDelete(func_name);
    if (func_context == nullptr)
        return std::nullopt; // plugin owns the namespace but implements no handler

    auto r = WasmEdge_MemoryInstanceSetData(
        memory_context,
        reinterpret_cast<uint8_t const*>(payload_json.data()),
        buf_ptr,
        static_cast<uint32_t>(payload_json.size()));
    if (!WasmEdge_ResultOK(r))
    {
        mir::log_error("handle_plugin_command: failed to write payload to WASM memory: %s",
            WasmEdge_ResultGetMessage(r));
        return std::nullopt;
    }

    WasmEdge_Value params[3];
    params[0] = WasmEdge_ValueGenI32(static_cast<int32_t>(buf_ptr));
    params[1] = WasmEdge_ValueGenI32(static_cast<int32_t>(payload_json.size()));
    params[2] = WasmEdge_ValueGenI32(static_cast<int32_t>(BUF_SIZE));

    WasmEdge_Value returns[1];
    r = WasmEdge_ExecutorInvoke(self->executor_context.get(), func_context, params, 3, returns, 1);
    if (!WasmEdge_ResultOK(r))
    {
        mir::log_error("handle_plugin_command: invocation failed for namespace '%s': %s",
            ns.c_str(), WasmEdge_ResultGetMessage(r));
        return std::nullopt;
    }

    int32_t const bytes_written = WasmEdge_ValueGetI32(returns[0]);
    if (bytes_written < 0)
        return std::nullopt; // plugin declined to handle the command
    if (static_cast<uint32_t>(bytes_written) > BUF_SIZE)
    {
        mir::log_error("handle_plugin_command: plugin '%s' reported %d bytes but buffer is only %u",
            it->name.c_str(), bytes_written, BUF_SIZE);
        return std::nullopt;
    }

    uint8_t* const mem_base = WasmEdge_MemoryInstanceGetPointer(memory_context, 0, 0);
    return std::string(reinterpret_cast<char const*>(mem_base + buf_ptr),
        static_cast<size_t>(bytes_written));
}

PluginWindowPlacement PluginManagerImpl::from_c(miracle_placement_t placement, PluginHandle plugin_handle)
{
    PluginWindowPlacement result;
    result.strategy = static_cast<miracle_window_management_strategy_t>(placement.strategy);
    switch (result.strategy)
    {
    case miracle_window_management_strategy_tiled:
    {
        result.tiled.container = self->bridge->resolve_container(placement.tiled_placement.parent_internal);
        result.tiled.index = placement.tiled_placement.index;
        result.tiled.scheme = from_layout(placement.tiled_placement.layout_scheme);
        break;
    }
    case miracle_window_management_strategy_freestyle:
    {
        result.freestyle.rectangle = geom::Rectangle(
            from_point(placement.freestyle_placement.top_left),
            from_size(placement.freestyle_placement.size));
        result.freestyle.layer = static_cast<MirDepthLayer>(placement.freestyle_placement.depth_layer);
        result.freestyle.workspace = self->bridge->resolve_workspace(placement.freestyle_placement.workspace_internal);
        result.freestyle.handle = plugin_handle;
        std::memcpy(&result.freestyle.transform, placement.freestyle_placement.transform, sizeof(float) * 16);
        result.freestyle.alpha = placement.freestyle_placement.alpha;
        result.freestyle.resizable = placement.freestyle_placement.resizable;
        result.freestyle.movable = placement.freestyle_placement.movable;
        break;
    }
    default:
        break;
    }
    return result;
}

/// Factory entry point resolved by the host via dlsym(). Returns a heap-allocated
/// PluginManagerImpl; the host owns it and deletes it before dlclose()-ing the
/// module. Declared extern "C" to keep the symbol name stable and unmangled.
extern "C" miracle::PluginManager* miracle_wm_create_plugin_manager()
{
    return new miracle::PluginManagerImpl();
}

#endif
