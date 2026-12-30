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

#ifndef MIRACLE_WINDOW_SPECIFICATION_MATCHERS_H
#define MIRACLE_WINDOW_SPECIFICATION_MATCHERS_H

#include <gmock/gmock.h>
#include <miral/window_specification.h>

namespace miracle
{
namespace test
{
    inline auto has_state(MirWindowState state)
    {
        return testing::Truly([state](miral::WindowSpecification const& spec)
        {
            return spec.state() && spec.state().value() == state;
        });
    }

    inline auto has_any_state()
    {
        return testing::Truly([](miral::WindowSpecification const& spec)
        {
            return spec.state().has_value();
        });
    }

    inline auto has_depth_layer(MirDepthLayer layer)
    {
        return testing::Truly([layer](miral::WindowSpecification const& spec)
        {
            return spec.depth_layer() && spec.depth_layer().value() == layer;
        });
    }
}
}

#endif // MIRACLE_WINDOW_SPECIFICATION_MATCHERS_H
