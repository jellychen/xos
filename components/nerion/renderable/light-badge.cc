/**
 * @file light-badge.cc
 * @brief Paint compact graphite light controls with one reusable mesh per role.
 */
#include "light-badge.h"
#include "../scene/geometry.h"
#include "../scene/material/basic.h"
#include <array>
#include <cmath>
#include <numbers>

namespace XOS::Nerion::Detail {
namespace {

/** @brief One ring in logical pixels, with a linear color and alpha. */
struct Stop {
    float radius_;
    Color color_;
};

/**
 * @brief Join adjacent rings without overlapping transparent fringes.
 * @param stops Ordered radial profile from the center out.
 * @return Immutable geometry shared by all devices and viewports.
 */
std::shared_ptr<const Geometry> Disc(std::initializer_list<Stop> stops) {
    constexpr int              sides = 48;
    std::vector<Vertex>        vertices;
    std::vector<Color>         colors;
    std::vector<std::uint32_t> indices;
    vertices.reserve(stops.size() * sides);
    colors.reserve(stops.size() * sides);
    indices.reserve((stops.size() - 1) * sides * 6);
    for (const auto& stop : stops) {
        const auto base = static_cast<std::uint32_t>(vertices.size());
        for (unsigned i = 0; i < sides; ++i) {
            const float angle = i * (2.f * std::numbers::pi_v<float> / sides);
            vertices.push_back(Vertex{
                .position_ = {stop.radius_ * std::cos(angle), stop.radius_ * std::sin(angle), 0},
                .normal_   = {                             0,                              0, 1}
            });
            colors.push_back(stop.color_);
            if (base) {
                const auto a = base + i, b = base + (i + 1) % sides;
                indices.insert(indices.end(), {a - sides, a, b, b, b - sides, a - sides});
            }
        }
    }
    return std::make_shared<Geometry>(
        std::move(vertices),
        std::move(indices),
        std::vector<SkinVertex>{},
        std::vector<MorphTarget>{},
        std::vector<Geometry::SecondaryUv>{},
        std::move(colors));
}

/** @brief Blend the guide into the editor pass without lighting or depth writes. */
void Surface(
    const GuideFrame&                      frame,
    const std::shared_ptr<const Geometry>& mesh,
    const Matrix&                          matrix,
    float                                  opacity) {
    MeshBasicMaterial material;
    material.opacity_              = opacity;
    material.transparent_          = true;
    material.fog_                  = false;
    material.depth_test_           = false;
    material.depth_write_override_ = false;
    material.force_single_pass_    = true;
    material.side_                 = MaterialSide::DOUBLE;
    frame.draws_.push_back(Draw{
        .geometry_  = mesh,
        .material_  = DrawMaterial{material},
        .transform_ = matrix,
        .model_     = Matrix{1}});
}
}

/**
 * @brief Subtle falloff at the diffuser edges leaves the model visible.
 * @param frame Active editor pass.
 * @param contour Unit plane to clip space.
 * @param opacity Inherited overlay opacity.
 */
void DrawLightPanel(const GuideFrame& frame, const Matrix& contour, float opacity) {
    static const std::shared_ptr<const Geometry> plane = [] {
        std::vector<Vertex> points;
        for (const auto& xy : {
                 glm::vec2{ 0,  0},
                 glm::vec2{-1, -1},
                 glm::vec2{ 1, -1},
                 glm::vec2{ 1,  1},
                 glm::vec2{-1,  1}
        }) {
            points.push_back(Vertex{
                .position_ = {xy.x, xy.y, 0},
                  .normal_ = {   0,    0, 1}
            });
        }
        std::vector<Color> colors(5, Color{1.f, .69f, .29f, .045f});
        colors[0] = Color{1.f, .87f, .64f, .13f};
        return std::make_shared<Geometry>(
            std::move(points),
            std::vector<std::uint32_t>{0, 1, 2, 0, 2, 3, 0, 3, 4, 0, 4, 1},
            std::vector<SkinVertex>{},
            std::vector<MorphTarget>{},
            std::vector<Geometry::SecondaryUv>{},
            std::move(colors));
    }();
    Surface(frame, plane, contour, opacity);
}

/**
 * @brief Keep thin highlights visible against both a white emitter and a black background.
 * @param frame Editor pass.
 * @param center Logical center.
 * @param role Shared radial profile.
 * @param opacity Layer opacity.
 */
void DrawLightBadge(const GuideFrame& frame, glm::vec2 center, LightBadge role, float opacity) {
    constexpr Color dark{.009f, .011f, .016f, .98f}, face{.045f, .049f, .059f, 1},
        rim{.35f, .38f, .42f, .94f}, amber{1.f, .55f, .12f, 1}, pale{1.f, .89f, .65f, 1},
        shadow{0, 0, 0, .42f}, clear{0, 0, 0, 0};
    static const std::array profiles{
        Disc({{0, face}, {10, dark}, {11, rim}, {11.45f, rim}, {12, shadow}, {13.4f, clear}}
        ),
        Disc({{0, face}, {11, dark}, {11.7f, amber}, {12.5f, amber}, {13, shadow}, {15, clear}}
        ),
        Disc({{0, face}, {8.4f, dark}, {9.1f, rim}, {9.7f, shadow}, {11, clear}}
        ),
        Disc({{0, pale}, {2.5f, amber}, {3, pale}, {3.55f, dark}, {4.2f, shadow}, {5, clear}}
        ),
        Disc(
            {{0, pale},
              {1.9f, amber},
              {2.5f, dark},
              {5.4f, dark},
              {6.2f, amber},
              {7.1f, pale},
              {7.8f, dark},
              {8.8f, dark},
              {10.f, clear}}
        )
    };
    Surface(frame, profiles[static_cast<unsigned>(role)], frame.Placement(center), opacity);
}
}
