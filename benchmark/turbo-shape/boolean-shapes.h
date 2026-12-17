/**
 * @file boolean-shapes.h
 * @brief Generates indexed solid pairs with reproducible contacts, holes and intersections.
 */

#ifndef TS_TEST_BOOLEAN_SHAPES_H
#define TS_TEST_BOOLEAN_SHAPES_H

#include "solid-fixtures.h"

#include <cmath>
#include <random>
#include <utility>

#include <glm/gtc/matrix_transform.hpp>

namespace XOS::TS::Test {

/**
 * @brief Builds a closed prism with optional alternating radii for concave caps.
 * @param n Number of sides around the axis.
 * @param center Center in model coordinates.
 * @param radius Outer circumradius.
 * @param height Distance from the center to each cap.
 * @param inner Radius multiplier for odd corners.
 * @param phase Rotation about the vertical axis in radians.
 * @return Solid with two polygon caps and one quad per side.
 */
inline Solid Prism(int n, glm::vec3 center, float radius, float height, float inner, float phase) {
    CsgPolygonBuilder builder;
    std::vector<int>  top, bottom;
    for (int i = 0; i < n; ++i) {
        const double angle = phase + 2 * std::numbers::pi * i / n;
        const float  r     = radius * (i % 2 ? inner : 1);
        const auto   p     = center + glm::vec3(r * std::cos(angle), r * std::sin(angle), 0);
        bottom.push_back(builder.AddVertex(p.x, p.y, p.z - height));
        top.push_back(builder.AddVertex(p.x, p.y, p.z + height));
    }

    for (int i = 0; i < n; ++i) {
        const int j = (i + 1) % n;
        builder.AddFace(bottom[i], bottom[j], top[j], top[i]);
    }
    std::reverse(bottom.begin(), bottom.end());
    builder.AddFace(bottom);
    builder.AddFace(top);
    return builder.Build();
}

/**
 * @brief Bakes one transform into the shared input buffer before either solver runs.
 * @param input Convex-faced tool to transform.
 * @param transform Affine placement of the tool.
 * @return Triangle shell, avoiding slightly nonplanar quads after float rounding.
 */
inline Solid Placed(const Solid& input, const glm::mat4& transform) {
    /**
     * @brief Writer for regression tests.
     */
    class Writer final : public CsgPolygonMeshAdapter {
    public:

        explicit Writer(const glm::mat4& matrix) : matrix_(matrix) {
        }

        void NewVertex(float x, float y, float z) override {
            const auto p = matrix_ * glm::vec4(x, y, z, 1);
            output_.AddVertex(p.x, p.y, p.z);
        }

        void NewFace(const int* ids, unsigned count) override {
            for (unsigned i = 2; i < count; ++i) {
                output_.AddFace(ids[0], ids[i - 1], ids[i]);
            }
        }

        /**
         * @brief Transform in the current coordinate frame.
         */
        const glm::mat4& matrix_;

        /**
         * @brief Output.
         */
        CsgPolygonBuilder output_;
    };

    Writer writer(transform);
    input->LoopAsMeshSoup(&writer);
    return writer.output_.Build();
}

/**
 * @brief Makes one of twenty solid configurations without retaining earlier meshes.
 * @param id Unique pair number from zero to 49999.
 * @return Two oriented closed solids with independently varied dimensions.
 */
inline std::pair<Solid, Solid> StressPair(unsigned id) {
    std::mt19937    random(0x34e789u + id);
    auto            unit   = [&] { return static_cast<float>(random() >> 8) * 0x1p-24f; };
    auto            offset = [&] { return unit() * 1.8f - 0.9f; };
    const float     x      = 0.75f + (id * 7919u % 50000u) / 100000.f;
    const float     y = 0.8f + 0.35f * unit(), z = 0.72f + 0.45f * unit();
    const float     r = 0.23f + 0.39f * unit(), h = 1.3f + 0.45f * unit();
    const glm::vec3 c{offset(), offset(), offset()};
    const glm::vec3 ext{x, y, z};
    auto            base  = Box(-ext, ext);
    const auto      sides = 6 + 2 * static_cast<int>(random() % 6);
    const glm::vec3 origin(0);
    switch (id % 20) {
    case 0:  return {base, Box(c - glm::vec3(r), c + glm::vec3(r))};
    case 1:  return {base, Box({-r, -r, -h}, {r, r, h})};
    case 2:  return {base, Box({x, -r, -r}, {x + h, r, r})};
    case 3:  return {base, Box({x, y, -r}, {x + h, y + r, r})};
    case 4:  return {base, Box({x, y, z}, {x + r, y + r, z + h})};
    case 5:  return {base, Box({-r, -y, -z}, {h, r, z})};
    case 6:  return {base, Box({-r, -r, c.z * 0.5f}, {r, r, h})};
    case 7:  return {base, Box({-r, -r, -r}, {r * 0.8f, r * 0.7f, h * 0.27f})};
    case 8:  return {base, Box({x + 0.01f, -y, -z}, {x + h, r, r})};
    case 9:  return {base, Box({x - 0.0005f, -r, -r}, {x + h, r, r})};
    case 10:
    case 11: {
        const glm::vec3 size{r, h, r + 0.35f};
        auto            tilted = Box(-size, size);
        const glm::vec3 axis{offset(), offset(), offset()};
        tilted = Placed(
            tilted,
            glm::rotate(glm::translate(glm::mat4(1), c), unit() * 3.f, glm::normalize(axis)));
        return {base, tilted};
    }
    case 12: return {Sphere(10, origin, x), Sphere(10, c, 0.5f + r)};
    case 13: return {base, Sphere(12, c, 0.52f + r)};
    case 14: return {base, Prism(sides, origin, r, h, 1, unit())};
    case 15: return {base, Prism(sides, origin, r, h, 0.5f, unit())};
    case 16: return {Prism(sides, origin, x, z, 1, unit()), Prism(8, c, r + 0.3f, h, 1, unit())};
    case 17:
        return {Prism(sides, origin, x, z, 0.58f, unit()), Box(c - glm::vec3(r), c + glm::vec3(r))};
    case 18: {
        auto tool = Prism(sides, origin, r, 2.5f, 1, unit());
        tool      = Placed(tool, glm::rotate(glm::mat4(1), unit() * 0.65f, glm::vec3(0, 1, 0)));
        return {base, tool};
    }
    default: {
        auto cutter = Box({-r, -r, -3}, {r, r, 3});
        cutter      = Placed(cutter, glm::rotate(glm::mat4(1), unit() * 0.65f, glm::vec3(0, 1, 0)));
        return {base, cutter};
    }
    }
}

}

#endif
