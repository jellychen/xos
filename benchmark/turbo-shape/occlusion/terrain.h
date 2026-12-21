/**
 * @file terrain.h
 * @brief Deterministic indexed terrain and interior queries with known visibility.
 */

#ifndef TS_TEST_OCCLUSION_TERRAIN_H
#define TS_TEST_OCCLUSION_TERRAIN_H

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <random>
#include <vector>

#include <glm/vec3.hpp>

namespace XOS::TS::Test {

/**
 * @brief World-space eye used by both visibility and picking workloads.
 */
constexpr glm::vec3 kEye(0.25f, -0.15f, 2.5f);

/**
 * @brief Samples a smooth, nonplanar height field on the square [-1, 1] squared.
 * @param x Horizontal coordinate.
 * @param y Vertical coordinate.
 * @return Height in model units, bounded by 0.12 in magnitude.
 */
[[nodiscard]] inline float Height(float x, float y) noexcept {
    return 0.08f * std::sin(7 * x) * std::cos(6 * y) + 0.04f * std::sin(11 * x + 3 * y);
}

/**
 * @brief Creates two upward-facing triangles per cell and optionally permutes whole faces.
 */
struct Terrain {
    /**
     * @brief Interleaved model-space XYZ coordinates shared by adjacent cells.
     */
    std::vector<float> vertices_;

    /**
     * @brief Three original vertex indices per triangle in the current submission order.
     */
    std::vector<std::uint32_t> indices_;

    /**
     * @brief Generates one regular sampling of the analytic terrain.
     * @param columns Positive cell count along X.
     * @param rows Positive cell count along Y.
     * @throws std::bad_alloc If the fixture exceeds available memory.
     */
    Terrain(std::uint32_t columns, std::uint32_t rows) {
        /*
         * Reserve the final sizes so fixture growth stays outside the measured build.
         */
        vertices_.reserve(3 * (columns + 1) * (rows + 1));
        indices_.reserve(6 * columns * rows);
        for (std::uint32_t row = 0; row <= rows; ++row) {
            const float y = 2.0f * row / rows - 1;
            for (std::uint32_t column = 0; column <= columns; ++column) {
                const float x = 2.0f * column / columns - 1;
                vertices_.insert(vertices_.end(), {x, y, Height(x, y)});
                if (column < columns && row < rows) {
                    const auto a = row * (columns + 1) + column;
                    const auto b = a + columns + 1;
                    indices_.insert(indices_.end(), {a, a + 1, b, b, a + 1, b + 1});
                }
            }
        }
    }

    /**
     * @brief Shuffles triples in place without changing positions, winding or memory footprint.
     */
    void Shuffle() {
        /*
         * A fixed seed makes the second layout repeatable across all measured passes.
         */
        std::mt19937 engine(271828);
        for (auto remaining = indices_.size() / 3; remaining > 1; --remaining) {
            const auto index = std::uniform_int_distribution<std::size_t>(0, remaining - 1)(engine);
            for (std::size_t corner = 0; corner < 3; ++corner) {
                std::swap(indices_[3 * index + corner], indices_[3 * (remaining - 1) + corner]);
            }
        }
    }
};

/**
 * @brief Generates alternating visible and hidden points well inside the terrain perimeter.
 * @param count Number of world-space XYZ records.
 * @return Packed random targets, with even ordinals above the terrain and odd ones below.
 * @throws std::bad_alloc If the result cannot be allocated.
 */
[[nodiscard]] inline std::vector<float> Targets(std::size_t count) {
    /*
     * Offsets exceed tessellation error yet keep many visible targets inside the root box.
     */
    std::mt19937                          engine(314159);
    std::uniform_real_distribution<float> sample(-0.8f, 0.8f);
    std::vector<float>                    points(3 * count);
    for (std::size_t i = 0; i < count; ++i) {
        const float x     = sample(engine);
        const float y     = sample(engine);
        points[3 * i]     = x;
        points[3 * i + 1] = y;
        points[3 * i + 2] = Height(x, y) + (i % 2 ? -0.035f : 0.035f);
    }
    return points;
}

}

#endif
