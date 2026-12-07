/**
 * @file fatline-showcase.h
 * @brief Desktop contact sheet for hard and analytic single-sample Line2 coverage.
 */

#ifndef NXR_BENCHMARK_FATLINE_SHOWCASE_H
#define NXR_BENCHMARK_FATLINE_SHOWCASE_H

#include "../../../components/nerion/renderable/line-2.h"
#include "../../../components/nerion/scene/camera/perspective.h"
#include "../../../components/nerion/scene/scene.h"

#include <array>
#include <cmath>
#include <memory>
#include <span>

namespace XOS::Nerion::sample {

/**
 * @brief Populate matching hard-edge and analytic-coverage panels in a single View.
 * @param scene Scene to which the test strokes and their backing panels are added.
 * @return Camera framing both columns at the desktop viewer's default aspect ratio.
 */
inline PerspectiveCamera ConfigureFatlineShowcase(Scene& scene) {
    // Use a single raster sample so the right column demonstrates geometric coverage.
    scene.SetMsaaSamples(1);
    const auto background = Geometry::Plane(2.65f, 3.38f);
    constexpr Color kSlate{0.016f, 0.029f, 0.046f, 1};
    constexpr Color kSea{0.055f, 0.73f, 0.66f, 1};
    constexpr Color kSky{0.09f, 0.45f, 0.94f, 1};
    constexpr Color kAmber{0.99f, 0.62f, 0.21f, 1};
    constexpr Color kRose{0.96f, 0.24f, 0.43f, 1};

    const auto add = [&](std::span<const PointVertex> points, const LineMaterial& material,
                         float x, PrimitiveTopology topology = PrimitiveTopology::LINE_STRIP) {
        auto line = std::make_shared<Line2>(Line2::CreateGeometry(points, topology), material);
        line->position_.x_ = x;
        scene.Add(line);
    };

    // The same geometry and material values are repeated on both sides, with one coverage change.
    for (const float x : {-1.45f, 1.45f}) {
        auto panel = std::make_shared<Mesh>(background, MeshBasicMaterial{kSlate});
        panel->position_.Set(x, 0, -0.04f);
        scene.Add(panel);

        const std::array path{
            PointVertex{{-1.05f, 0.88f, 0}, kSea}, PointVertex{{-0.55f, 1.22f, 0}, kSky},
            PointVertex{{-0.05f, 0.71f, 0}, kRose}, PointVertex{{0.48f, 1.12f, 0}, kAmber},
            PointVertex{{1.03f, 0.79f, 0}, kSea}};
        LineMaterial solid;
        solid.antialias_     = x > 0;
        solid.width_         = 15;
        solid.vertex_colors_ = true;
        add(path, solid, x);

        // A sinusoidal path keeps the dash phase through each shared segment endpoint.
        std::array<PointVertex, 97> wave{};
        for (std::size_t i = 0; i < wave.size(); ++i) {
            const auto t = static_cast<float>(i) / (wave.size() - 1);
            wave[i].position_.Set(-1.08f + 2.16f * t, 0.13f + 0.19f * std::sin(12.56637f * t), 0);
        }
        auto dash = solid;
        dash.vertex_colors_ = false;
        dash.width_         = 5;
        dash.color_         = kSea;
        dash.dashed_        = true;
        dash.dash_size_     = 0.13f;
        dash.gap_size_      = 0.065f;
        add(wave, dash, x);

        // Near-parallel diagonals make subpixel steps and endpoint loss easy to see.
        for (int row = 0; row < 5; ++row) {
            const float y = -0.4f - 0.14f * row;
            const std::array stroke{
                PointVertex{{-1.04f, y - 0.12f, 0}}, PointVertex{{1.04f, y + 0.08f, 0}}};
            auto thin = dash;
            thin.dashed_ = false;
            thin.color_  = row < 3 ? kSky : kAmber;
            thin.width_  = row < 3 ? (3.0f - row) : (4.5f - row);
            add(stroke, thin, x);
        }
    }
    PerspectiveCamera camera{39};
    camera.position_.z_ = 5.8f;
    return camera;
}

}  // namespace XOS::Nerion::sample
#endif
