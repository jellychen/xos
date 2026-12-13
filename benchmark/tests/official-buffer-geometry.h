/**
 * @file official-buffer-geometry.h
 * @brief Native counterparts of the r187 indexed, triangle and point examples.
 */

#ifndef NXR_TESTS_OFFICIAL_BUFFER_GEOMETRY_H
#define NXR_TESTS_OFFICIAL_BUFFER_GEOMETRY_H

#include "official-frame-sequence.h"
#include "../../components/nerion/renderable/points.h"
#include "../../components/nerion/scene/camera/perspective.h"
#include "../../components/nerion/scene/light/ambient.h"
#include "../../components/nerion/scene/light/directional.h"
#include "../../components/nerion/scene/light/hemisphere.h"
#include "../../components/nerion/scene/mesh.h"
#include "../../components/nerion/scene/scene.h"

#include <glm/geometric.hpp>
#include <glm/vec3.hpp>

#include <bit>
#include <cmath>
#include <cstdint>
#include <memory>
#include <string_view>
#include <vector>

namespace XOS::Nerion::test {

/**
 * @brief Convert the authored sRGB colors before optional normalized byte packing.
 * @param channel Three.js setRGB input in the unit interval.
 * @param packed Whether the example stores truncated linear bytes.
 */
inline float BufferChannel(double channel, bool packed) {
    const double linear =
        channel < 0.04045 ? channel / 12.92 : std::pow((channel + 0.055) / 1.055, 2.4);
    return static_cast<float>(packed ? std::floor(linear * 255.0) / 255.0 : linear);
}

/**
 * @brief Recreate the indexed grid, including both triangle diagonals and vertex normals.
 * @param scene Receives the grid and its hemispherical light.
 */
inline std::shared_ptr<Mesh> AddIndexedGrid(Scene& scene) {
    std::vector<Vertex>        vertices;
    std::vector<Color>         colors;
    std::vector<std::uint32_t> indices;
    vertices.reserve(121);
    colors.reserve(121);
    indices.reserve(600);
    for (unsigned row = 0; row <= 10; ++row) {
        for (unsigned column = 0; column <= 10; ++column) {
            /*
             * Reverse Y for geometry only. The original color ramp increases downwards.
             */
            vertices.push_back({
                {2.f * column - 10, 10 - 2.f * row, 0},
                {},
                {0, 0, 1}
            });
            colors.push_back(
                {BufferChannel(column / 10.0, false), BufferChannel(row / 10.0, false), 1, 1});
            if (row < 10 && column < 10) {
                const unsigned b = row * 11 + column;
                indices.insert(indices.end(), {b + 1, b, b + 12, b, b + 11, b + 12});
            }
        }
    }
    auto geometry = std::make_shared<Geometry>(
        std::move(vertices),
        std::move(indices),
        std::vector<SkinVertex>{},
        std::vector<MorphTarget>{},
        std::vector<Geometry::SecondaryUv>{},
        std::move(colors));
    scene.CreateChild<HemisphereLight>()->intensity_ = 3;
    MeshPhongMaterial material;
    material.double_sided_ = true;
    return scene.CreateChild<Mesh>(geometry, material);
}

/**
 * @brief Restart the browser's unsigned 32-bit coordinate sequence for each scene.
 * @return A generator whose values match the double precision JavaScript samples.
 */
inline auto BufferSequence() {
    return [seed = std::uint32_t{187}]() mutable {
        seed = seed * 1664525u + 1013904223u;
        return seed / 4294967296.0;
    };
}

/**
 * @brief Render non-indexed Phong triangles with flat normals and per-face color.
 * @param scene Receives two directional lights and a constant ambient contribution.
 * @param packed Expand signed short normals and unsigned byte colors into native streams.
 * @return The mesh whose rotation follows the official page clock.
 */
inline std::shared_ptr<Mesh> AddBufferTriangles(Scene& scene, bool packed) {
    auto                next  = BufferSequence();
    const unsigned      count = packed ? 500000 : 160000;
    std::vector<Vertex> vertices;
    std::vector<Color>  colors;
    vertices.reserve(count * 3);
    colors.reserve(count * 3);
    const auto channel = [packed](double value, double scale) {
        return static_cast<float>(packed ? std::trunc(value * scale) / scale : value);
    };
    for (unsigned i = 0; i < count; ++i) {
        /*
         * Generate face normals before narrowing coordinates to floats. Taking
         * the cross product of rounded positions changes sharp specular peaks.
         */
        const glm::dvec3 rgb{next(), next(), next()};
        const auto       corner = [&]() {
            return rgb * 800.0 - 400.0 + glm::dvec3{next(), next(), next()} * 12.0 - 6.0;
        };
        const auto  a = corner(), b = corner(), c = corner();
        const auto  n = glm::normalize(glm::cross(c - b, a - b));
        const Color tint{
            channel(rgb.r, 255),
            channel(rgb.g, 255),
            channel(rgb.b, 255),
            packed ? 1.f : float(next())};
        for (const auto& v : {a, b, c}) {
            vertices.push_back({
                {float(v.x), float(v.y), float(v.z)},
                {},
                {channel(n.x, 32767), channel(n.y, 32767), channel(n.z, 32767)}
            });
            colors.push_back(tint);
        }
    }
    auto geometry = std::make_shared<Geometry>(
        std::move(vertices),
        std::vector<std::uint32_t>{},
        std::vector<SkinVertex>{},
        std::vector<MorphTarget>{},
        std::vector<Geometry::SecondaryUv>{},
        std::move(colors));
    const float ambient = BufferChannel(0.8, false);
    scene.CreateChild<AmbientLight>(Color{ambient, ambient, ambient, 1});
    const Color white{1, 1, 1, 1};
    scene.CreateChild<DirectionalLight>(white, 1.5f)->position_.Set(1, 1, 1);
    scene.CreateChild<DirectionalLight>(white, 4.5f)->position_.Set(0, -1, 0);
    const float       diffuse = BufferChannel(213.0 / 255, false);
    MeshPhongMaterial material;
    material.color_                = {diffuse, diffuse, diffuse, 1};
    material.specular_             = white;
    material.shininess_            = 250;
    material.double_sided_         = true;
    material.transparent_          = !packed;
    material.depth_write_override_ = true;
    return scene.CreateChild<Mesh>(geometry, material);
}

/**
 * @brief Use the same deterministic coordinate stream for both source layouts.
 * @param scene Receives one cloud with all 500000 points.
 * @param packed Decode the interleaved example's normalized byte RGB into native PointVertex.
 */
inline std::shared_ptr<Points> AddBufferPoints(Scene& scene, bool packed) {
    auto                     next = BufferSequence();
    std::vector<PointVertex> points;
    points.reserve(500000);
    for (unsigned i = 0; i < 500000; ++i) {
        /*
         * Positions and colors are derived from the same double before rounding.
         * Changing the generation order moves overlapping particles between pixels.
         */
        const double x = next(), y = next(), z = next();
        points.push_back({
            {float(x * 1000 - 500), float(y * 1000 - 500), float(z * 1000 - 500)},
            {BufferChannel(x, packed), BufferChannel(y, packed), BufferChannel(z, packed), 1}
        });
    }
    PointsMaterial material;
    material.size_          = 15;
    material.vertex_colors_ = true;
    return scene.CreateChild<Points>(std::make_shared<Geometry>(std::move(points)), material);
}

/**
 * @brief Bake the attribute-free page's deterministic vertex IDs into a native mesh.
 * @param scene Receives ten thousand triangles, in the original vertex order.
 * @return The unlit object animated by the same frame clock as the official example.
 * @details This tests rendering parity, not a general user-provided shader API.
 */
inline std::shared_ptr<Mesh> AddProceduralTriangles(Scene& scene) {
    const auto hash = [](std::uint32_t bits) {
        bits += bits << 10;
        bits ^= bits >> 6;
        bits += bits << 3;
        bits ^= bits >> 11;
        return bits + (bits << 15);
    };
    const auto noise = [&](unsigned id, unsigned axis) {
        const auto seed = std::bit_cast<std::uint32_t>(float(id));
        const auto lane = std::bit_cast<std::uint32_t>(float(axis));
        return float(hash(seed ^ hash(lane)) & 0x7fffffu) / 8388608.f;
    };
    std::vector<Vertex> vertices;
    std::vector<Color>  colors;
    vertices.reserve(30000);
    colors.reserve(30000);
    for (unsigned i = 0; i < 30000; ++i) {
        /*
         * Triangle centers share one seed. A second seed adds per-vertex jitter.
         * The original fragment writes display RGB directly and ignores scene fog.
         */
        const auto coordinate = [&](unsigned axis) {
            return 2 * noise(i / 3, axis) - 1 + (2 * noise(i, axis) - 1) / 64;
        };
        const auto channel = [&](unsigned axis) {
            return BufferChannel(0.25f + 0.75f * noise(i / 3, axis), false);
        };
        vertices.push_back({
            {coordinate(0), coordinate(1), coordinate(2)},
            {},
            {0, 0, 1}
        });
        colors.push_back({channel(0), channel(1), channel(2), 1});
    }
    auto geometry = std::make_shared<Geometry>(
        std::move(vertices),
        std::vector<std::uint32_t>{},
        std::vector<SkinVertex>{},
        std::vector<MorphTarget>{},
        std::vector<Geometry::SecondaryUv>{},
        std::move(colors));
    MeshBasicMaterial material;
    material.side_              = MaterialSide::DOUBLE;
    material.unlit_.alpha_mode_ = MeshBasicOptions::AlphaMode::OPAQUE_ALPHA;
    return scene.CreateChild<Mesh>(geometry, material);
}

/**
 * @brief Capture and time the same retained scene without recreating geometry per pose.
 * @param kind Registered official example option.
 * @param run Consumer of the view and deterministic animation tick.
 */
inline auto WithBufferGeometry(std::string_view kind, const auto& run) {
    const bool procedural = kind == "--official-buffer-procedural";
    const bool grid       = kind == "--official-buffer-indexed";
    const bool points =
        kind == "--official-buffer-points" || kind == "--official-buffer-interleaved";
    PerspectiveCamera camera{27, points ? 5.f : 1.f, 3500};
    camera.position_.z_ = procedural ? 4 : grid ? 64 : 2750;
    Scene scene;
    scene.SetMsaaSamples(points ? 1 : 4);
    /*
     * Match the bottom-up canvas sample locations for triangle silhouettes.
     * Single-sample point sprites do not need an explicit resolve.
     */
    scene.mirrored_msaa_ = !points;
    const float dark  = BufferChannel(5.0 / 255, false);
    scene.background_ = Color{dark, dark, dark, 1};
    std::shared_ptr<Object3D> object;
    if (procedural) {
        object = AddProceduralTriangles(scene);
    } else if (grid) {
        object = AddIndexedGrid(scene);
    } else {
        scene.fog_ = Fog{scene.background_.value(), 2000, 3500};
        if (points) {
            object = AddBufferPoints(scene, kind == "--official-buffer-interleaved");
        } else {
            object = AddBufferTriangles(scene, kind == "--official-buffer-uint");
        }
    }
    const SceneView view{scene, camera};
    return run(
        view, [&](unsigned frame) { object->rotation_.Set(frame / 240.f, frame / 120.f, 0); });
}

}  // namespace XOS::Nerion::test
#endif
