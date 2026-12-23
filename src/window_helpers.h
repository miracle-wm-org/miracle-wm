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

#ifndef MIRACLEWM_WINDOW_HELPERS_H
#define MIRACLEWM_WINDOW_HELPERS_H

#include "mir_version_manager.h"
#include "window_controller.h"

#include <miral/window_info.h>
#include <miral/window_specification.h>
#include <optional>

namespace miracle
{
namespace window_helpers
{
    miral::WindowSpecification copy_from(miral::WindowInfo const&);

    /// Whether \p info describes a desktop background.
    bool is_background(miral::WindowInfo const& info);

    /// Records a state that was requested for a hidden window in \p pending, so that
    /// it is applied when the window is next shown.
    ///
    /// Mir requests [mir_window_state_restored] whenever a client commits a buffer to
    /// a hidden surface, as it takes the commit to mean that the client wants to be
    /// mapped. That says nothing about the state that the window should be shown in, so
    /// it does not replace the state that the window was hidden with. A client that
    /// changes its own state while it is hidden is never reported as restored, because
    /// Mir reports the state of a hidden surface as [mir_window_state_hidden].
    ///
    /// \param pending the state that the window will be shown with, if it has one
    /// \param requested the state as it was requested by Mir
    /// \param resolved the state that the container is willing to honor for \p requested
    void defer_state(std::optional<RestoreResult>& pending, MirWindowState requested, MirWindowState resolved);

    /// Unset (clear) a miral WindowSpecification optional field, supporting both the
    /// modern std::optional API (Mir >= 2.29) and the legacy mir::optional_value API.
    template <typename Optional>
    inline void reset_optional(Optional& optional)
    {
#ifdef MIR_VERSION_2_29_OR_GREATER
        optional.reset();
#else
        optional.consume();
#endif
    }
}
}

#endif // MIRACLEWM_WINDOW_HELPERS_H
