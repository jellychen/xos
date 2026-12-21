/**
 * @file reflector.cc
 * @brief Validate mirror geometry and capture controls.
 */

#include "reflector.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <stdexcept>

namespace XOS::Nerion {

/**
 * @brief Construct a planar mesh and configure its independent reflected-camera capture.
 * @param geometry Triangles in a local XY plane facing +Z.
 * @param options Color and capture controls copied into the mirror.
 */
Reflector::Reflector(std::shared_ptr<const Geometry> geometry, const ReflectorOptions& options)
    : Mesh(
          std::move(geometry),
          MeshBasicMaterial{
              {0, 0, 0, 1}
}) {
    ValidateGeometry(*GetGeometry());
    SetOptions(options);
    cast_shadow_    = false;
    receive_shadow_ = false;
}

/**
 * @brief Check that a proposed mirror retains valid triangles in the local plane.
 * @param geometry Candidate vertex snapshot to inspect.
 */
void Reflector::ValidateGeometry(const Geometry& geometry) const {
    Mesh::ValidateGeometry(geometry);
    if (!geometry.LocalBounds() ||
        std::ranges::any_of(geometry.Vertices(), [](const Vertex& vertex) {
            return std::abs(vertex.position_.z_) > 1e-5f;
        })) {
        throw std::invalid_argument("A reflector needs triangles in its local XY plane");
    }
}

/**
 * @brief Validate all inputs before replacing the current capture settings.
 * @param options Settings to copy after validation succeeds.
 */
void Reflector::SetOptions(const ReflectorOptions& options) {
    const auto&      tint = options.color_;
    const std::array channels{tint.r_, tint.g_, tint.b_};
    if (!(options.resolution_scale_ > 0 && options.resolution_scale_ <= 1) ||
        !(options.clip_bias_ >= 0 && options.clip_bias_ < 1) ||
        !std::has_single_bit(options.samples_) || options.samples_ > 8 ||
        !std::ranges::all_of(channels, [](float value) { return value >= 0 && value <= 1; })) {
        throw std::invalid_argument("Invalid planar reflector capture settings");
    }
    if (const auto& fade = options.depth_fade_;
        fade && (!(fade->max_distance_ > 0 && std::isfinite(fade->max_distance_)) ||
                 !(fade->opacity_ >= 0 && fade->opacity_ <= 1))) {
        throw std::invalid_argument("Invalid planar depth fade distance or opacity");
    }
    options_ = options;
}

}  // namespace XOS::Nerion
