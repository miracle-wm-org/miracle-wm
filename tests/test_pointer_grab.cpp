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

#include "pointer_grab.h"

#include <gtest/gtest.h>

using namespace miracle;
namespace geom = mir::geometry;

namespace
{
geom::Rectangle const fullscreen {
    { 0,    0    },
    { 1920, 1080 }
};
}

TEST(PointerGrabTest, AnchorToCursorCentersWindowGrabbedAtCenter)
{
    auto const top_left = pointer_grab::anchor_to_cursor(fullscreen, { 400, 300 }, 960, 540);
    ASSERT_TRUE(top_left);
    EXPECT_EQ(*top_left, (geom::Point { 760, 390 }));
}

TEST(PointerGrabTest, AnchorToCursorKeepsRelativePosition)
{
    // Grabbed 3/4 of the way across, so the cursor stays 3/4 of the way across.
    auto const top_left = pointer_grab::anchor_to_cursor(fullscreen, { 400, 300 }, 1440, 810);
    ASSERT_TRUE(top_left);
    EXPECT_EQ(*top_left, (geom::Point { 1140, 585 }));
}

TEST(PointerGrabTest, AnchorToCursorAccountsForOutputOffset)
{
    geom::Rectangle const offset_fullscreen {
        { 1920, 0    },
        { 1920, 1080 }
    };
    auto const top_left = pointer_grab::anchor_to_cursor(offset_fullscreen, { 400, 300 }, 1920 + 960, 540);
    ASSERT_TRUE(top_left);
    EXPECT_EQ(*top_left, (geom::Point { 1920 + 760, 390 }));
}

TEST(PointerGrabTest, AnchorToCursorReturnsNulloptForEmptyFullscreenArea)
{
    geom::Rectangle const empty {
        { 0, 0 },
        { 0, 0 }
    };
    EXPECT_FALSE(pointer_grab::anchor_to_cursor(empty, { 400, 300 }, 10, 10));
}
