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

#include "render/sampler_registry.h"
#include "stub_configuration.h"
#include <algorithm>
#include <gtest/gtest.h>

using namespace miracle;

class SamplerRegistryTest : public testing::Test
{
public:
    SamplerRegistry registry { std::make_shared<test::StubConfiguration>() };
};

TEST_F(SamplerRegistryTest, RegisterSinglePassWindowShaderYieldsOnePassEntry)
{
    auto id = registry.register_window_shader({ "vec4 effect(vec2 uv) { return vec4(1); }" });
    ASSERT_EQ(registry.window_shader_pass_count(id), 1u);
}

TEST_F(SamplerRegistryTest, RegisterWindowShaderStoresAllPasses)
{
    std::vector<std::string> passes = {
        "vec4 effect(vec2 uv) { return src(uv); }",
        "vec4 effect(vec2 uv) { return src(uv) * 0.5; }",
        "vec4 effect(vec2 uv) { return src(uv); }",
    };
    auto id = registry.register_window_shader(passes);
    ASSERT_EQ(registry.window_shader_pass_count(id), 3u);
    ASSERT_EQ(registry.window_shader_pass(id, 0), passes[0]);
    ASSERT_EQ(registry.window_shader_pass(id, 1), passes[1]);
    ASSERT_EQ(registry.window_shader_pass(id, 2), passes[2]);
    ASSERT_FALSE(registry.window_shader_pass(id, 3).has_value());
}

TEST_F(SamplerRegistryTest, IdsAreMonotonicFromFive)
{
    auto id0 = registry.register_window_shader({ "vec4 effect(vec2 uv) { return vec4(1); }" });
    auto id1 = registry.register_window_shader({ "vec4 effect(vec2 uv) { return vec4(0); }" });
    auto id2 = registry.register_window_shader({ "vec4 effect(vec2 uv) { return vec4(0.5); }" });
    ASSERT_EQ(id0, 5);
    ASSERT_EQ(id1, 6);
    ASSERT_EQ(id2, 7);
}

TEST_F(SamplerRegistryTest, MultipleRegistrationsAccumulate)
{
    std::vector<uint8_t> ids;
    for (int i = 0; i < 8; ++i)
        ids.push_back(registry.register_window_shader({ "vec4 effect(vec2 uv) { return vec4(1); }" }));
    for (auto id : ids)
        ASSERT_EQ(registry.window_shader_pass_count(id), 1u);
}

TEST_F(SamplerRegistryTest, RemoveShadersForPluginRemovesOnlyMatchingEntries)
{
    auto id_a = registry.register_window_shader({ "vec4 effect(vec2 uv) { return vec4(1); }" }, 1u);
    auto id_b = registry.register_window_shader({ "vec4 effect(vec2 uv) { return vec4(0); }" }, 2u);
    auto id_a2 = registry.register_window_shader({ "vec4 effect(vec2 uv) { return vec4(0.5); }" }, 1u);

    auto removed = registry.remove_shaders_for_plugin(1u);

    ASSERT_EQ(removed.size(), 2u);
    ASSERT_NE(std::find(removed.begin(), removed.end(), id_a), removed.end());
    ASSERT_NE(std::find(removed.begin(), removed.end(), id_a2), removed.end());
    ASSERT_FALSE(registry.window_shader_pass_count(id_a).has_value());
    ASSERT_FALSE(registry.window_shader_pass_count(id_a2).has_value());
    ASSERT_EQ(registry.window_shader_pass_count(id_b), 1u);
}

TEST_F(SamplerRegistryTest, RemoveShadersForPluginLeavesUnownedEntries)
{
    auto id_unowned = registry.register_window_shader({ "vec4 effect(vec2 uv) { return vec4(1); }" });
    auto id_owned = registry.register_window_shader({ "vec4 effect(vec2 uv) { return vec4(0); }" }, 3u);

    auto removed = registry.remove_shaders_for_plugin(3u);

    ASSERT_EQ(removed.size(), 1u);
    ASSERT_FALSE(registry.window_shader_pass_count(id_owned).has_value());
    ASSERT_EQ(registry.window_shader_pass_count(id_unowned), 1u);

    // An unowned shader is never removed by any plugin unload.
    auto removed_none = registry.remove_shaders_for_plugin(0u);
    ASSERT_TRUE(removed_none.empty());
    ASSERT_EQ(registry.window_shader_pass_count(id_unowned), 1u);
}

TEST_F(SamplerRegistryTest, IdsStayMonotonicAfterRemoval)
{
    auto id0 = registry.register_window_shader({ "vec4 effect(vec2 uv) { return vec4(1); }" }, 1u);
    registry.remove_shaders_for_plugin(1u);
    auto id1 = registry.register_window_shader({ "vec4 effect(vec2 uv) { return vec4(0); }" }, 1u);
    ASSERT_EQ(id0, 5);
    ASSERT_EQ(id1, 6);
}

TEST_F(SamplerRegistryTest, ScreenShaderIsEmptyByDefault)
{
    auto state = registry.screen_shader_state();
    ASSERT_FALSE(state.passes.has_value());
    ASSERT_EQ(state.generation, 0u);
}

TEST_F(SamplerRegistryTest, SetScreenShaderStoresPassesAndBumpsGeneration)
{
    std::vector<std::string> const passes = {
        "vec4 effect(vec2 uv) { return src(uv); }",
        "vec4 effect(vec2 uv) { return src(uv) * 0.5; }",
    };
    registry.set_screen_shader(passes, 1u);

    auto state = registry.screen_shader_state();
    ASSERT_TRUE(state.passes.has_value());
    ASSERT_EQ(state.passes->size(), 2u);
    ASSERT_EQ((*state.passes)[0], passes[0]);
    ASSERT_EQ((*state.passes)[1], passes[1]);
    ASSERT_EQ(state.generation, 1u);
}

TEST_F(SamplerRegistryTest, ClearScreenShaderResetsPassesAndBumpsGeneration)
{
    registry.set_screen_shader(std::vector<std::string> { "vec4 effect(vec2 uv) { return vec4(1); }" }, 1u);
    registry.set_screen_shader(std::nullopt, 1u);

    auto state = registry.screen_shader_state();
    ASSERT_FALSE(state.passes.has_value());
    ASSERT_EQ(state.generation, 2u);
}

TEST_F(SamplerRegistryTest, RemoveShadersForPluginClearsOwnedScreenShader)
{
    registry.set_screen_shader(std::vector<std::string> { "vec4 effect(vec2 uv) { return vec4(1); }" }, 1u);
    registry.remove_shaders_for_plugin(1u);

    auto state = registry.screen_shader_state();
    ASSERT_FALSE(state.passes.has_value());
    ASSERT_EQ(state.generation, 2u);
}

TEST_F(SamplerRegistryTest, RemoveShadersForPluginLeavesScreenShaderOwnedByOther)
{
    std::vector<std::string> const passes = { "vec4 effect(vec2 uv) { return vec4(1); }" };
    registry.set_screen_shader(passes, 1u);
    registry.remove_shaders_for_plugin(2u);

    auto state = registry.screen_shader_state();
    ASSERT_TRUE(state.passes.has_value());
    ASSERT_EQ(state.passes->size(), 1u);
    ASSERT_EQ(state.generation, 1u);
}

TEST_F(SamplerRegistryTest, GeometryShaderSourceIsRetrievableById)
{
    auto const id = registry.register_window_geometry_shader("layout(triangles) in;\nlayout(triangle_strip, max_vertices = 3) out;\nvoid main() {}\n");
    auto const source = registry.geometry_shader_source(id);
    ASSERT_TRUE(source.has_value());
    ASSERT_EQ(*source, "layout(triangles) in;\nlayout(triangle_strip, max_vertices = 3) out;\nvoid main() {}\n");
    ASSERT_FALSE(registry.geometry_shader_source(id + 1).has_value());
}

TEST_F(SamplerRegistryTest, GeometryShadersShareIdsWithWindowShaders)
{
    auto const window_id = registry.register_window_shader({ "vec4 effect(vec2 uv) { return vec4(1); }" });
    auto const geometry_id = registry.register_window_geometry_shader("layout(triangles) in;\nlayout(triangle_strip, max_vertices = 3) out;\nvoid main() {}\n");
    ASSERT_NE(window_id, geometry_id);
}

TEST_F(SamplerRegistryTest, RemoveShadersForPluginRemovesItsGeometryShaders)
{
    auto const owned = registry.register_window_geometry_shader("layout(triangles) in;\nlayout(triangle_strip, max_vertices = 3) out;\nvoid main() {}\n", 1u);
    auto const other = registry.register_window_geometry_shader("layout(triangles) in;\nlayout(triangle_strip, max_vertices = 3) out;\nvoid main() {}\n", 2u);

    auto const removed = registry.remove_shaders_for_plugin(1u);

    ASSERT_EQ(removed, std::vector<uint8_t> { owned });
    ASSERT_FALSE(registry.geometry_shader_source(owned).has_value());
    ASSERT_TRUE(registry.geometry_shader_source(other).has_value());
}
