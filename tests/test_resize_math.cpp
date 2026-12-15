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

#include "render/resize_math.h"
#include <gtest/gtest.h>

using namespace miracle::resize;
namespace geom = mir::geometry;

namespace
{
geom::Rectangle rect(int x, int y, int width, int height)
{
    return {
        { x,     y      },
        { width, height }
    };
}

void expect_rect(mir::gl::RectF const& actual, float x, float y, float width, float height)
{
    EXPECT_FLOAT_EQ(actual.x, x);
    EXPECT_FLOAT_EQ(actual.y, y);
    EXPECT_FLOAT_EQ(actual.width, width);
    EXPECT_FLOAT_EQ(actual.height, height);
}

geom::Size const no_margins { 0, 0 };
}

TEST(ResizeMathTest, content_is_drawn_at_the_clip_area_when_above_the_minimum_size)
{
    auto const dst = content_destination(rect(10, 20, 300, 200), { 100, 100 }, no_margins);
    expect_rect(dst, 10.f, 20.f, 300.f, 200.f);
}

TEST(ResizeMathTest, content_is_drawn_at_the_clip_area_when_there_is_no_minimum_size)
{
    auto const dst = content_destination(rect(10, 20, 300, 200), { 0, 0 }, no_margins);
    expect_rect(dst, 10.f, 20.f, 300.f, 200.f);
}

TEST(ResizeMathTest, content_is_not_squashed_below_the_minimum_size)
{
    auto const dst = content_destination(rect(10, 20, 300, 200), { 400, 250 }, no_margins);
    expect_rect(dst, 10.f, 20.f, 400.f, 250.f);
}

TEST(ResizeMathTest, minimum_size_is_applied_on_each_axis_on_its_own)
{
    auto const dst = content_destination(rect(10, 20, 300, 200), { 400, 100 }, no_margins);
    expect_rect(dst, 10.f, 20.f, 400.f, 200.f);
}

TEST(ResizeMathTest, content_is_drawn_at_the_minimum_size_when_the_clip_area_matches_it)
{
    auto const dst = content_destination(rect(0, 0, 400, 300), { 400, 300 }, no_margins);
    expect_rect(dst, 0.f, 0.f, 400.f, 300.f);
}

TEST(ResizeMathTest, margins_are_taken_off_of_the_clip_area)
{
    auto const dst = content_destination(rect(10, 20, 300, 200), { 0, 0 }, { 10, 6 });
    expect_rect(dst, 15.f, 23.f, 290.f, 194.f);
}

TEST(ResizeMathTest, margins_are_taken_off_of_the_minimum_size)
{
    auto const dst = content_destination(rect(10, 20, 300, 200), { 410, 256 }, { 10, 6 });
    expect_rect(dst, 15.f, 23.f, 400.f, 250.f);
}

TEST(ResizeMathTest, content_is_never_smaller_than_a_pixel)
{
    auto const dst = content_destination(rect(0, 0, 4, 4), { 0, 0 }, { 10, 10 });
    expect_rect(dst, 5.f, 5.f, 1.f, 1.f);
}
