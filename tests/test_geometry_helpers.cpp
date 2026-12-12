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

#include "geometry_helpers.h"

#include <gmock/gmock.h>
#include <gtest/gtest.h>

namespace geom = mir::geometry;

using namespace miracle;
using namespace testing;

TEST(GeometryHelpersCentredIn, centres_a_smaller_size_within_the_area)
{
    geom::Rectangle const area {
        { 0,   0   },
        { 800, 600 }
    };
    EXPECT_THAT(geometry_helpers::centred_in(area, { 400, 300 }), Eq(geom::Point { 200, 150 }));
}

TEST(GeometryHelpersCentredIn, centres_relative_to_an_area_that_is_not_at_the_origin)
{
    geom::Rectangle const area {
        { 800,  20  },
        { 1000, 600 }
    };
    EXPECT_THAT(geometry_helpers::centred_in(area, { 400, 300 }), Eq(geom::Point { 1100, 170 }));
}

TEST(GeometryHelpersCentredIn, clamps_to_the_top_left_of_the_area_when_the_size_is_larger)
{
    geom::Rectangle const area {
        { 800,  0   },
        { 1000, 600 }
    };
    EXPECT_THAT(geometry_helpers::centred_in(area, { 1200, 900 }), Eq(geom::Point { 800, 0 }));
}

TEST(GeometryHelpersCentredIn, clamps_each_dimension_independently)
{
    geom::Rectangle const area {
        { 0,   0   },
        { 800, 600 }
    };
    EXPECT_THAT(geometry_helpers::centred_in(area, { 400, 900 }), Eq(geom::Point { 200, 0 }));
}
