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

#include "render/blur_math.h"
#include <glm/gtc/matrix_transform.hpp>
#include <gtest/gtest.h>

using namespace miracle::blur;

namespace
{
int constexpr screen_width = 1920;
int constexpr screen_height = 1080;
PixelRect constexpr viewport { 0, 0, screen_width, screen_height };

/// Screen coordinates (y down) to clip space (y up), as the renderer's
/// projection does for vertices at depth zero.
glm::mat4 screen_to_clip()
{
    glm::mat4 m = glm::translate(glm::mat4(1.f), glm::vec3 { -1.f, 1.f, 0.f });
    return glm::scale(m, glm::vec3 { 2.f / screen_width, -2.f / screen_height, 1.f });
}

PixelRect bounds_of(glm::vec2 top_left, glm::vec2 size, glm::mat4 const& transform = glm::mat4(1.f),
    glm::mat4 const& display_transform = glm::mat4(1.f))
{
    return framebuffer_bounds(top_left, size, top_left + size / 2.f, transform, glm::mat4(1.f),
        display_transform * screen_to_clip(), viewport);
}
}

TEST(BlurMathTest, FramebufferBoundsFlipsScreenYIntoGlY)
{
    auto const bounds = bounds_of({ 100.f, 100.f }, { 200.f, 50.f });
    EXPECT_EQ(bounds, (PixelRect { 100, screen_height - 150, 200, 50 }));
}

TEST(BlurMathTest, FramebufferBoundsFollowsTheWindowTransformAboutItsCenter)
{
    auto const half = glm::scale(glm::mat4(1.f), glm::vec3 { 0.5f, 0.5f, 1.f });
    auto const bounds = bounds_of({ 100.f, 100.f }, { 200.f, 100.f }, half);
    EXPECT_EQ(bounds, (PixelRect { 150, screen_height - 175, 100, 50 }));
}

TEST(BlurMathTest, FramebufferBoundsFollowsTheDisplayTransform)
{
    auto const inverted = glm::scale(glm::mat4(1.f), glm::vec3 { -1.f, -1.f, 1.f });
    auto const bounds = bounds_of({ 100.f, 100.f }, { 200.f, 50.f }, glm::mat4(1.f), inverted);
    EXPECT_EQ(bounds, (PixelRect { screen_width - 300, 100, 200, 50 }));
}

TEST(BlurMathTest, FramebufferBoundsIsOffsetByTheViewport)
{
    PixelRect const letterboxed { 0, 60, screen_width, screen_height };
    auto const bounds = framebuffer_bounds({ 0.f, 0.f }, { 10.f, 10.f }, { 5.f, 5.f }, glm::mat4(1.f),
        glm::mat4(1.f), screen_to_clip(), letterboxed);
    EXPECT_EQ(bounds, (PixelRect { 0, 60 + screen_height - 10, 10, 10 }));
}

TEST(BlurMathTest, FramebufferBoundsRoundsOutwards)
{
    auto const bounds = bounds_of({ 10.5f, 10.f }, { 9.f, 10.f });
    EXPECT_EQ(bounds.x, 10);
    EXPECT_EQ(bounds.width, 10);
}

TEST(BlurMathTest, ReachGrowsWithPassesAndOffset)
{
    EXPECT_EQ(reach(0, 2.5f), 0);
    EXPECT_EQ(reach(1, 2.f), 6);
    EXPECT_EQ(reach(3, 2.5f), 53);
    EXPECT_GT(reach(4, 2.5f), reach(3, 2.5f));
    EXPECT_GT(reach(3, 3.f), reach(3, 2.5f));
    EXPECT_EQ(reach(3, 0.f), 0);
}

TEST(BlurMathTest, PadAndClampGrowsInsideTheBounds)
{
    EXPECT_EQ(pad_and_clamp({ 100, 100, 50, 50 }, 10, viewport), (PixelRect { 90, 90, 70, 70 }));
}

TEST(BlurMathTest, PadAndClampStopsAtTheBounds)
{
    EXPECT_EQ(pad_and_clamp({ 5, 5, 50, 50 }, 10, viewport), (PixelRect { 0, 0, 65, 65 }));
    EXPECT_EQ(pad_and_clamp({ screen_width - 10, 0, 10, 10 }, 10, viewport),
        (PixelRect { screen_width - 20, 0, 20, 20 }));
}

TEST(BlurMathTest, PadAndClampIsEmptyOutsideTheBounds)
{
    EXPECT_TRUE(pad_and_clamp({ -500, -500, 100, 100 }, 10, viewport).empty());
    EXPECT_TRUE(pad_and_clamp({ screen_width + 50, 0, 100, 100 }, 10, viewport).empty());
}

TEST(BlurMathTest, LevelSizeHalvesRoundingUpAndNeverReachesZero)
{
    EXPECT_EQ(level_size({ 5, 8 }, 0), glm::ivec2(5, 8));
    EXPECT_EQ(level_size({ 5, 8 }, 1), glm::ivec2(3, 4));
    EXPECT_EQ(level_size({ 5, 8 }, 2), glm::ivec2(2, 2));
    EXPECT_EQ(level_size({ 5, 8 }, 3), glm::ivec2(1, 1));
    EXPECT_EQ(level_size({ 5, 8 }, 6), glm::ivec2(1, 1));
}

TEST(BlurMathTest, TranslucencyAndVisibilityFollowAlpha)
{
    EXPECT_FALSE(is_translucent(1.f));
    EXPECT_TRUE(is_translucent(0.8f));
    EXPECT_TRUE(is_visible(0.01f));
    EXPECT_FALSE(is_visible(0.f));
}

TEST(BlurMathTest, SubtractWithoutHolesIsTheWholeRect)
{
    PixelRect const window { 10, 20, 300, 200 };
    EXPECT_EQ(subtract(window, {}), std::vector<PixelRect> { window });
}

TEST(BlurMathTest, SubtractOfAFullyOpaqueWindowIsEmpty)
{
    PixelRect const window { 10, 20, 300, 200 };
    EXPECT_TRUE(subtract(window, { window }).empty());
    EXPECT_TRUE(subtract(window, {
                                     { 0, 0, 400, 400 }
    })
            .empty());
}

TEST(BlurMathTest, SubtractOfAHoleOutsideLeavesTheRect)
{
    PixelRect const window { 10, 20, 300, 200 };
    EXPECT_EQ(subtract(window, {
                                   { 500, 500, 10, 10 }
    }),
        std::vector<PixelRect> { window });
}

TEST(BlurMathTest, SubtractLeavesTheUncoveredAreaWithoutOverlap)
{
    PixelRect const window { 0, 0, 100, 100 };
    auto const pieces = subtract(window, {
                                             { 25, 25, 50, 50 }
    });
    EXPECT_EQ(pieces.size(), 4u);

    long long total = 0;
    for (auto const& piece : pieces)
    {
        total += area(piece);
        EXPECT_TRUE(intersection(piece, { 25, 25, 50, 50 }).empty());
        EXPECT_EQ(intersection(piece, window), piece);
    }
    EXPECT_EQ(total, 100 * 100 - 50 * 50);
}

TEST(BlurMathTest, SubtractOfAnOpaqueBodyLeavesTheCorners)
{
    // A client with rounded corners declares everything but its corners opaque.
    PixelRect const window { 0, 0, 100, 100 };
    auto const pieces = subtract(window, {
                                             { 8, 0, 84,  100 },
                                             { 0, 8, 100, 84  }
    });
    EXPECT_EQ(pieces.size(), 4u);
    for (auto const& piece : pieces)
        EXPECT_EQ(area(piece), 64);
}

TEST(BlurMathTest, SubtractFallsBackToTheBoundingBoxPastMaxPieces)
{
    PixelRect const window { 0, 0, 100, 100 };
    auto const pieces = subtract(window, {
                                             { 25, 25, 50, 50 }
    },
        2);
    EXPECT_EQ(pieces, std::vector<PixelRect> { window });
}

TEST(BlurMathTest, OverlappingRegionsMustMerge)
{
    EXPECT_TRUE(must_merge({
        { 0,  0, 100, 100 },
        { 90, 0, 100, 100 }
    }));
}

TEST(BlurMathTest, DistantRegionsAreBlurredApart)
{
    EXPECT_FALSE(must_merge({
        { 0,   0,   10, 10 },
        { 990, 990, 10, 10 }
    }));
}

TEST(BlurMathTest, RegionsThatFillTheirBoundingBoxMerge)
{
    // Touching but not overlapping, and covering the whole box between them.
    EXPECT_TRUE(must_merge({
        { 0,  0, 50, 100 },
        { 50, 0, 50, 100 }
    }));
}

TEST(BlurMathTest, OpacityFollowsAlpha)
{
    EXPECT_FLOAT_EQ(opacity(0.f), 0.f);
    EXPECT_FLOAT_EQ(opacity(0.6f), 0.6f);
    EXPECT_FLOAT_EQ(opacity(2.f), 1.f);
}

TEST(BlurMathTest, ContentMapFindsTheOppositeCornersOfAStrip)
{
    // The order that a triangle strip lists its corners in.
    glm::vec2 const positions[] = {
        { 10.f,  20.f  },
        { 10.f,  120.f },
        { 210.f, 20.f  },
        { 210.f, 120.f }
    };
    glm::vec2 const texcoords[] = {
        { 0.f, 0.f },
        { 0.f, 1.f },
        { 1.f, 0.f },
        { 1.f, 1.f }
    };
    auto const map = content_map(positions, texcoords, 4);

    EXPECT_EQ(map.texcoord_at({ 10.f, 20.f }), glm::vec2(0.f, 0.f));
    EXPECT_EQ(map.texcoord_at({ 210.f, 120.f }), glm::vec2(1.f, 1.f));
    EXPECT_EQ(map.texcoord_at({ 110.f, 70.f }), glm::vec2(0.5f, 0.5f));
}

TEST(BlurMathTest, ContentMapFollowsAFlippedBuffer)
{
    glm::vec2 const positions[] = {
        { 0.f,   0.f   },
        { 0.f,   100.f },
        { 100.f, 0.f   },
        { 100.f, 100.f }
    };
    glm::vec2 const texcoords[] = {
        { 0.f, 1.f },
        { 0.f, 0.f },
        { 1.f, 1.f },
        { 1.f, 0.f }
    };
    auto const map = content_map(positions, texcoords, 4);

    EXPECT_EQ(map.texcoord_at({ 0.f, 0.f }), glm::vec2(0.f, 1.f));
    EXPECT_EQ(map.texcoord_at({ 0.f, 100.f }), glm::vec2(0.f, 0.f));
    EXPECT_EQ(map.texcoord_lo(), glm::vec2(0.f, 0.f));
    EXPECT_EQ(map.texcoord_hi(), glm::vec2(1.f, 1.f));
}

TEST(BlurMathTest, ContentMapExtrapolatesPastAClippedQuad)
{
    // A quad clipped to the left half of its buffer.
    glm::vec2 const positions[] = {
        { 0.f,  0.f   },
        { 0.f,  100.f },
        { 50.f, 0.f   },
        { 50.f, 100.f }
    };
    glm::vec2 const texcoords[] = {
        { 0.f,  0.f },
        { 0.f,  1.f },
        { 0.5f, 0.f },
        { 0.5f, 1.f }
    };
    auto const map = content_map(positions, texcoords, 4);

    EXPECT_EQ(map.texcoord_at({ 100.f, 0.f }), glm::vec2(1.f, 0.f));
    EXPECT_EQ(map.texcoord_hi(), glm::vec2(0.5f, 1.f));
}

TEST(BlurMathTest, ContentMapShiftsWithTheWindow)
{
    glm::vec2 const positions[] = {
        { 0.f,   0.f   },
        { 100.f, 100.f }
    };
    glm::vec2 const texcoords[] = {
        { 0.f, 0.f },
        { 1.f, 1.f }
    };
    auto const map = content_map(positions, texcoords, 2).shifted({ 500.f, 0.f });

    EXPECT_EQ(map.texcoord_at({ 550.f, 50.f }), glm::vec2(0.5f, 0.5f));
}
