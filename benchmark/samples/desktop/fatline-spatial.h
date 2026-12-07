/**
 * @file fatline-spatial.h
 * @brief Perspective inspection scene for Line2 depth, joins and linewidth units.
 */

#ifndef NXR_BENCHMARK_FATLINE_SPATIAL_H
#define NXR_BENCHMARK_FATLINE_SPATIAL_H

#include "../../../components/nerion/renderable/line-2.h"
#include "../../../components/nerion/scene/camera/perspective.h"
#include "../../../components/nerion/scene/light/ambient.h"
#include "../../../components/nerion/scene/light/directional.h"
#include "../../../components/nerion/scene/material/phong.h"
#include "../../../components/nerion/scene/scene.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <memory>
#include <numbers>

namespace XOS::Nerion::sample {

/**
 * @brief Orbit a colored knot and compare two linewidth modes in the same 3D scene.
 */
class FatlineSpatialShowcase final {
public:

    /**
     * @brief Populate a single-sample scene with crossing strokes and an opaque occluder.
     * @param scene Scene used by the desktop viewer.
     */
    explicit FatlineSpatialShowcase(Scene& scene) {
        scene.SetMsaaSamples(1);
        constexpr float kTurn = 2.0f * std::numbers::pi_v<float>;
        const auto ramp = [](float t) {
            const auto channel = [t](float phase) {
                return 0.17f + 0.77f * (0.5f + 0.5f * std::cos(kTurn * (t + phase)));
            };
            return Color{channel(0.05f), channel(0.39f), channel(0.71f), 1};
        };

        // A torus knot passes in front of and behind itself. Its colors make the two paths
        // distinguishable at a crossover as the orbit camera changes position.
        std::array<PointVertex, 192> knot{};
        for (std::size_t i = 0; i < knot.size(); ++i) {
            const float t = static_cast<float>(i) / knot.size();
            const float a = kTurn * t;
            const float radius = 1.17f + 0.53f * std::cos(3 * a);
            knot[i] = {{radius * std::cos(2 * a), radius * std::sin(2 * a),
                        0.85f * std::sin(3 * a)}, ramp(t)};
        }
        LineMaterial stroke;
        stroke.width_         = 10;
        stroke.antialias_     = true;
        stroke.vertex_colors_ = true;
        stroke.dash_size_     = 0.19f;
        stroke.gap_size_      = 0.10f;
        knot_ = std::make_shared<Line2>(Line2::CreateGeometry(knot, PrimitiveTopology::LINE_LOOP), stroke);
        scene.Add(knot_);

        // A tilted dashed ring crosses behind the central mesh and reappears on the near side.
        std::array<PointVertex, 85> orbit{};
        for (std::size_t i = 0; i < orbit.size(); ++i) {
            const float a = kTurn * static_cast<float>(i) / (orbit.size() - 1);
            orbit[i].position_.Set(2.48f * std::cos(a), -0.28f + 0.73f * std::sin(a), 2.03f * std::sin(a));
        }
        stroke.width_         = 3;
        stroke.color_         = {0.17f, 0.62f, 0.92f, 1};
        stroke.vertex_colors_ = false;
        stroke.dashed_        = true;
        stroke.dash_size_     = 0.19f;
        stroke.gap_size_      = 0.14f;
        scene.Add(std::make_shared<Line2>(Line2::CreateGeometry(orbit), stroke));

        MeshPhongMaterial surface;
        surface.color_     = {0.071f, 0.12f, 0.216f, 1};
        surface.shininess_ = 38;
        auto sphere = std::make_shared<Mesh>(Geometry::Sphere(0.79f, 48, 32), surface);
        sphere->position_.Set(0, 0.12f, -0.10f);
        scene.Add(sphere);
        auto key = std::make_shared<DirectionalLight>(Color{0.66f, 0.83f, 1, 1}, 2.1f);
        key->position_.Set(-4, 6, 3);
        scene.Add(key);
        auto rim = std::make_shared<DirectionalLight>(Color{0.38f, 0.45f, 1, 1}, 1.5f);
        rim->position_.Set(3, 1, -4);
        scene.Add(rim);
        scene.Add(std::make_shared<AmbientLight>(Color{0.52f, 0.63f, 1, 1}, 0.65f));

        // The floor grid gives a stable depth and perspective cue during rotation.
        std::array<PointVertex, 56> grid{};
        for (std::size_t i = 0; i < grid.size() / 4; ++i) {
            const float p = -3.9f + 0.6f * static_cast<float>(i);
            grid[i * 4 + 0].position_.Set(-3.9f, -1.82f, p);
            grid[i * 4 + 1].position_.Set( 3.9f, -1.82f, p);
            grid[i * 4 + 2].position_.Set(p, -1.82f, -3.9f);
            grid[i * 4 + 3].position_.Set(p, -1.82f,  3.9f);
        }
        stroke.width_  = 1;
        stroke.color_  = {0.019f, 0.034f, 0.061f, 1};
        stroke.dashed_ = false;
        scene.Add(std::make_shared<Line2>(
            Line2::CreateGeometry(grid, PrimitiveTopology::LINE_SEGMENTS), stroke));
    }

    /**
     * @brief Position the perspective camera after a mouse drag.
     * @param camera Camera used by the current SceneView.
     * @param dx Horizontal drag in logical pixels.
     * @param dy Vertical drag in logical pixels.
     */
    void Orbit(PerspectiveCamera& camera, double dx = 0, double dy = 0) noexcept {
        yaw_   = std::remainder(yaw_ - static_cast<float>(dx) * 0.009f, 2 * std::numbers::pi_v<float>);
        pitch_ = std::clamp(pitch_ + static_cast<float>(dy) * 0.009f, -1.25f, 1.25f);
        const float radius = distance_ * std::cos(pitch_);
        camera.position_.Set(radius * std::sin(yaw_), distance_ * std::sin(pitch_),
                             radius * std::cos(yaw_));
        camera.LookAt(0, -0.16f, 0);
    }

    /**
     * @brief Swap the knot between constant pixel width and perspective-scaled world width.
     */
    void ToggleWorldUnits() noexcept {
        auto& stroke = knot_->material_;
        stroke.world_units_ = !stroke.world_units_;
        stroke.width_       = stroke.world_units_ ? 0.091f : 10.0f;
    }

    /**
     * @brief Keep the geometry in place and change the knot to a dashed stroke or back.
     */
    void ToggleDashes() noexcept {
        knot_->material_.dashed_ = !knot_->material_.dashed_;
    }

private:

    /** @brief Stroke whose material is controlled by the viewer. */
    std::shared_ptr<Line2> knot_;

    /** @brief Orbit angles in radians and fixed viewing radius in scene units. */
    float yaw_{0.51f};
    float pitch_{0.37f};
    float distance_{7.8f};
};

}  // namespace XOS::Nerion::sample
#endif
