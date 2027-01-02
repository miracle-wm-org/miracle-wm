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

#include "grid_layout.h"

#include <algorithm>
#include <gtest/gtest.h>

using namespace miracle;
namespace geom = mir::geometry;

namespace
{
geom::Rectangle const BOUNDS {
    { 100,  50   },
    { 1920, 1080 }
};

grid_layout::Options const OPTIONS {};

float const CENTER_X = 100.f + 1920.f / 2.f;
float const CENTER_Y = 50.f + 1080.f / 2.f;

geom::Rectangle window_of(size_t index)
{
    auto const width = 400 + 130 * static_cast<int>(index % 4);
    auto const height = 300 + 70 * static_cast<int>(index % 3);
    return geom::Rectangle {
        { 0,     0      },
        { width, height }
    };
}

std::vector<geom::Rectangle> windows(size_t count)
{
    std::vector<geom::Rectangle> result;
    for (size_t i = 0; i < count; i++)
        result.push_back(window_of(i));
    return result;
}

bool overlaps(carousel_layout::Placement const& a, carousel_layout::Placement const& b)
{
    return a.x < b.x + b.width
        && b.x < a.x + a.width
        && a.y < b.y + b.height
        && b.y < a.y + a.height;
}
}

TEST(GridLayout, EmptyInputProducesNoSlots)
{
    EXPECT_TRUE(grid_layout::compute(BOUNDS, {}, OPTIONS).empty());
}

TEST(GridLayout, ASingleWindowSitsInTheMiddle)
{
    auto const slots = grid_layout::compute(BOUNDS, windows(1), OPTIONS);
    ASSERT_EQ(1u, slots.size());
    EXPECT_NEAR(CENTER_X, slots[0].x + slots[0].width / 2.f, 0.01f);
    EXPECT_NEAR(CENTER_Y, slots[0].y + slots[0].height / 2.f, 0.01f);
}

TEST(GridLayout, EveryWindowSharesOneScaleAndKeepsItsAspect)
{
    for (size_t count : { 1u, 2u, 5u, 12u, 30u })
    {
        auto const input = windows(count);
        auto const slots = grid_layout::compute(BOUNDS, input, OPTIONS);
        ASSERT_EQ(count, slots.size());

        auto const scale = slots[0].width / static_cast<float>(input[0].size.width.as_int());
        for (size_t i = 0; i < count; i++)
        {
            EXPECT_NEAR(scale, slots[i].width / static_cast<float>(input[i].size.width.as_int()), 0.001f);
            EXPECT_NEAR(scale, slots[i].height / static_cast<float>(input[i].size.height.as_int()), 0.001f);
        }
    }
}

TEST(GridLayout, NeverScalesAWindowAboveMaxScale)
{
    auto const input = windows(2);
    auto const slots = grid_layout::compute(BOUNDS, input, OPTIONS);
    for (size_t i = 0; i < input.size(); i++)
        EXPECT_LE(slots[i].width, static_cast<float>(input[i].size.width.as_int()) + 0.01f);
}

TEST(GridLayout, EverySlotIsInsideTheBounds)
{
    for (size_t count : { 1u, 3u, 7u, 16u, 30u })
    {
        for (auto const& slot : grid_layout::compute(BOUNDS, windows(count), OPTIONS))
        {
            EXPECT_GE(slot.x, 100.f);
            EXPECT_GE(slot.y, 50.f);
            EXPECT_LE(slot.x + slot.width, 100.f + 1920.f);
            EXPECT_LE(slot.y + slot.height, 50.f + 1080.f);
        }
    }
}

TEST(GridLayout, SlotsNeverOverlap)
{
    for (size_t count : { 2u, 3u, 7u, 16u, 30u })
    {
        auto const slots = grid_layout::compute(BOUNDS, windows(count), OPTIONS);
        for (size_t i = 0; i < slots.size(); i++)
        {
            for (size_t j = i + 1; j < slots.size(); j++)
                EXPECT_FALSE(overlaps(slots[i], slots[j])) << count << ": " << i << " and " << j;
        }
    }
}

TEST(GridLayout, TheGridIsCenteredOnTheBounds)
{
    for (size_t count : { 2u, 5u, 11u })
    {
        auto const slots = grid_layout::compute(BOUNDS, windows(count), OPTIONS);
        float top = slots[0].y, bottom = slots[0].y + slots[0].height;
        for (auto const& slot : slots)
        {
            top = std::min(top, slot.y);
            bottom = std::max(bottom, slot.y + slot.height);
        }

        EXPECT_NEAR(CENTER_Y, (top + bottom) / 2.f, 0.01f);
    }
}

TEST(GridLayout, EveryRowIsCenteredHorizontally)
{
    std::vector<geom::Rectangle> const input(5, geom::Rectangle {
                                                    { 0,   0   },
                                                    { 800, 600 }
    });
    auto const slots = grid_layout::compute(BOUNDS, input, OPTIONS);

    // Five equal windows land as a row of three over a row of two.
    ASSERT_FLOAT_EQ(slots[0].y, slots[2].y);
    ASSERT_FLOAT_EQ(slots[3].y, slots[4].y);
    ASSERT_LT(slots[2].y, slots[3].y);

    EXPECT_NEAR(CENTER_X, (slots[0].x + slots[2].x + slots[2].width) / 2.f, 0.01f);
    EXPECT_NEAR(CENTER_X, (slots[3].x + slots[4].x + slots[4].width) / 2.f, 0.01f);
}

TEST(GridLayout, WindowsFillRowsInInputOrder)
{
    auto const slots = grid_layout::compute(BOUNDS, windows(9), OPTIONS);
    for (size_t i = 1; i < slots.size(); i++)
    {
        bool const same_row = slots[i].x > slots[i - 1].x;
        bool const next_row = slots[i].y > slots[i - 1].y + slots[i - 1].height / 2.f;
        EXPECT_TRUE(same_row || next_row) << i;
    }
}

TEST(GridLayout, MoreRowsAreUsedWhenThatMakesTheWindowsBigger)
{
    std::vector<geom::Rectangle> const input(4, geom::Rectangle {
                                                    { 0,    0    },
                                                    { 1920, 1080 }
    });
    auto const slots = grid_layout::compute(BOUNDS, input, OPTIONS);
    EXPECT_FLOAT_EQ(slots[0].y, slots[1].y);
    EXPECT_FLOAT_EQ(slots[2].y, slots[3].y);
    EXPECT_LT(slots[1].y, slots[2].y);
}

TEST(GridLayout, VerticalNeighbourIsTheNearestSlotOfTheAdjacentRow)
{
    // A row of three over a row of two.
    std::vector<geom::Rectangle> const input(5, geom::Rectangle {
                                                    { 0,   0   },
                                                    { 800, 600 }
    });
    auto const slots = grid_layout::compute(BOUNDS, input, OPTIONS);

    EXPECT_EQ(3u, grid_layout::vertical_neighbour(slots, 0, 1));
    EXPECT_EQ(4u, grid_layout::vertical_neighbour(slots, 2, 1));
}

TEST(GridLayout, VerticalNeighbourStaysInTheSameColumnOfAnEvenGrid)
{
    std::vector<geom::Rectangle> const input(4, geom::Rectangle {
                                                    { 0,    0    },
                                                    { 1920, 1080 }
    });
    auto const slots = grid_layout::compute(BOUNDS, input, OPTIONS);

    EXPECT_EQ(2u, grid_layout::vertical_neighbour(slots, 0, 1));
    EXPECT_EQ(3u, grid_layout::vertical_neighbour(slots, 1, 1));
    EXPECT_EQ(0u, grid_layout::vertical_neighbour(slots, 2, -1));
    EXPECT_EQ(1u, grid_layout::vertical_neighbour(slots, 3, -1));
}

TEST(GridLayout, VerticalNeighbourWrapsBetweenTheFirstAndLastRows)
{
    std::vector<geom::Rectangle> const input(4, geom::Rectangle {
                                                    { 0,    0    },
                                                    { 1920, 1080 }
    });
    auto const slots = grid_layout::compute(BOUNDS, input, OPTIONS);

    EXPECT_EQ(2u, grid_layout::vertical_neighbour(slots, 0, -1));
    EXPECT_EQ(1u, grid_layout::vertical_neighbour(slots, 3, 1));
}

TEST(GridLayout, VerticalNeighbourOfASingleRowIsTheSlotItself)
{
    auto const slots = grid_layout::compute(BOUNDS, windows(2), OPTIONS);
    EXPECT_EQ(1u, grid_layout::vertical_neighbour(slots, 1, 1));
    EXPECT_EQ(1u, grid_layout::vertical_neighbour(slots, 1, -1));
}

TEST(GridLayout, RestShrinksASlotAboutItsCenter)
{
    carousel_layout::Placement const slot { .x = 100.f, .y = 200.f, .width = 540.f, .height = 270.f, .opacity = 1.f };
    auto const rest = grid_layout::rest(slot, grid_layout::Options { .hover_scale = 1.08f });

    EXPECT_NEAR(500.f, rest.width, 0.01f);
    EXPECT_NEAR(250.f, rest.height, 0.01f);
    EXPECT_NEAR(slot.x + slot.width / 2.f, rest.x + rest.width / 2.f, 0.01f);
    EXPECT_NEAR(slot.y + slot.height / 2.f, rest.y + rest.height / 2.f, 0.01f);
}

TEST(GridLayout, IsDeterministic)
{
    auto const input = windows(8);
    auto const first = grid_layout::compute(BOUNDS, input, OPTIONS);
    auto const second = grid_layout::compute(BOUNDS, input, OPTIONS);
    ASSERT_EQ(first.size(), second.size());
    for (size_t i = 0; i < first.size(); i++)
    {
        EXPECT_FLOAT_EQ(first[i].x, second[i].x);
        EXPECT_FLOAT_EQ(first[i].y, second[i].y);
        EXPECT_FLOAT_EQ(first[i].width, second[i].width);
        EXPECT_FLOAT_EQ(first[i].height, second[i].height);
    }
}

TEST(GridLayout, ArrangeOrdersWindowsByWhereTheyAre)
{
    // A two by two tiling, handed over in a scrambled order.
    std::vector<geom::Rectangle> const input {
        { { 960, 540 }, { 960, 540 } },
        { { 0, 0 },     { 960, 540 } },
        { { 0, 540 },   { 960, 540 } },
        { { 960, 0 },   { 960, 540 } }
    };

    EXPECT_EQ((std::vector<size_t> { 1, 3, 2, 0 }), grid_layout::arrange(BOUNDS, input, OPTIONS));
}

TEST(GridLayout, ArrangeKeepsSideBySideWindowsLeftToRight)
{
    std::vector<geom::Rectangle> const input {
        { { 1280, 0 }, { 640, 1080 } },
        { { 0, 0 },    { 640, 1080 } },
        { { 640, 0 },  { 640, 1080 } }
    };

    EXPECT_EQ((std::vector<size_t> { 1, 2, 0 }), grid_layout::arrange(BOUNDS, input, OPTIONS));
}

TEST(GridLayout, ArrangeLeavesWindowsThatShareAPositionInInputOrder)
{
    std::vector<geom::Rectangle> const input(5, geom::Rectangle {
                                                    { 0,   0   },
                                                    { 800, 600 }
    });

    EXPECT_EQ((std::vector<size_t> { 0, 1, 2, 3, 4 }), grid_layout::arrange(BOUNDS, input, OPTIONS));
}
