/**
 * @file mirror-plate.h
 * @brief Reflective plate with a planar mirror and a rounded, brushed perimeter.
 */

#ifndef NXR_SAMPLES_DESKTOP_MIRROR_PLATE_H
#define NXR_SAMPLES_DESKTOP_MIRROR_PLATE_H

#include "nerion/scene/mesh.h"
#include "nerion/scene/scene.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <memory>
#include <numbers>
#include <utility>
#include <vector>

namespace XOS::Nerion::sample {

/**
 * @brief Add the indirect-light demo's mirror plate, with its underside on the floor.
 */
inline void AddMirrorPlate(Scene& scene) {
    // The straight sides share the same corner centers at every height. Insetting a strip
    // therefore changes the corner radius by the same amount as it moves each straight side.
    constexpr float               halfWidth    = 0.46f;
    constexpr float               halfLength   = 0.805f;
    constexpr float               top          = 0.05f;
    constexpr float               cornerRadius = 0.055f;
    constexpr float               bevel        = 0.032f;
    constexpr int                 cornerSteps  = 4;
    constexpr int                 bevelSteps   = 3;
    constexpr int                 perimeter    = 4 * (cornerSteps + 1);
    constexpr float               quarterTurn  = std::numbers::pi_v<float> / 2;
    constexpr std::array<Vec2, 4> corners{
        {{halfWidth - cornerRadius, halfLength - cornerRadius},
         {-halfWidth + cornerRadius, halfLength - cornerRadius},
         {-halfWidth + cornerRadius, -halfLength + cornerRadius},
         {halfWidth - cornerRadius, -halfLength + cornerRadius}}
    };

    // Build the vertical skirt first, then roll its normals into the top over a quarter circle.
    std::vector<Vertex>        rim;
    std::vector<std::uint32_t> rimIndices;
    rim.reserve((bevelSteps + 3) * perimeter + 1);
    rimIndices.reserve((bevelSteps + 1) * perimeter * 6 + perimeter * 3);
    for (int strip = 0; strip <= bevelSteps + 1; ++strip) {
        const float turn   = quarterTurn * float(std::max(0, strip - 1)) / bevelSteps;
        const float radial = strip == bevelSteps + 1 ? 0.0f : std::cos(turn);
        const float up     = std::sin(turn);
        const float height = strip == 0 ? 0.0f : top - bevel * (1.0f - up);
        const float radius = cornerRadius - bevel * (1.0f - radial);
        for (int corner = 0; corner < 4; ++corner) {
            for (int i = 0; i <= cornerSteps; ++i) {
                const float angle = quarterTurn * (float(corner) + float(i) / cornerSteps);
                const float x     = std::cos(angle);
                const float z     = std::sin(angle);
                rim.push_back({
                    {corners[corner].x_ + radius * x, height, corners[corner].y_ + radius * z},
                    {},
                    {radial * x, up, radial * z},
                    {},
                    0
                });
            }
        }
        if (strip == 0) {
            continue;
        }
        const auto lower = std::uint32_t((strip - 1) * perimeter);
        const auto upper = std::uint32_t(strip * perimeter);
        for (std::uint32_t i = 0; i < perimeter; ++i) {
            const auto next = (i + 1) % perimeter;
            rimIndices.insert(
                rimIndices.end(),
                {lower + i, upper + i, upper + next, lower + i, upper + next, lower + next});
        }
    }

    // Reuse the finished rim positions verbatim where the independently shaded polished face
    // touches the bevel. Both adjacent primitives then rasterize an identical shared edge.
    std::vector<Vertex> mirror{
        {{0, top, 0}, {}, {0, 1, 0}, {}, 0}
    };
    std::vector<std::uint32_t> mirrorIndices;
    mirror.reserve(perimeter + 1);
    mirror.insert(mirror.end(), rim.end() - perimeter, rim.end());
    mirrorIndices.reserve(perimeter * 3);
    for (std::uint32_t i = 0; i < perimeter; ++i) {
        mirrorIndices.insert(mirrorIndices.end(), {0, (i + 1) % perimeter + 1, i + 1});
    }
    // Give the underside its own downward normals to keep the sample well formed from below.
    const auto underside = static_cast<std::uint32_t>(rim.size());
    rim.push_back({
        {0, 0, 0},
        {},
        {0, -1, 0},
        {},
        0
    });
    for (std::uint32_t i = 0; i < perimeter; ++i) {
        rim.push_back({
            rim[i].position_, {},
             {0, -1, 0},
             {},
             0
        });
        rimIndices.insert(
            rimIndices.end(), {underside, underside + i + 1, underside + (i + 1) % perimeter + 1});
    }

    const auto addSurface = [&](std::vector<Vertex>&&        vertices,
                                std::vector<std::uint32_t>&& indices,
                                const MeshStandardMaterial&  material) {
        auto mesh = std::make_shared<Mesh>(
            std::make_shared<const Geometry>(std::move(vertices), std::move(indices)), material);
        mesh->position_.z_    = 0.32f;
        mesh->cast_shadow_    = true;
        mesh->receive_shadow_ = true;
        scene.Add(std::move(mesh));
    };
    MeshStandardMaterial frame;
    frame.color_     = {0.42f, 0.48f, 0.54f, 1};
    frame.roughness_ = 0.6f;
    frame.metalness_ = 0.7f;
    addSurface(std::move(rim), std::move(rimIndices), frame);

    MeshStandardMaterial polished;
    polished.color_     = {0.65f, 0.71f, 0.8f, 1};
    polished.roughness_ = 0.18f;
    polished.metalness_ = 1.0f;
    addSurface(std::move(mirror), std::move(mirrorIndices), polished);
}

}  // namespace XOS::Nerion::sample

#endif
