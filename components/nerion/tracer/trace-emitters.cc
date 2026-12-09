/**
 * @file trace-emitters.cc
 * @brief Build and sample world-space emissive mesh lights.
 */

#include "trace-emitters.h"

#include <glm/geometric.hpp>

#include <algorithm>
#include <cmath>

namespace XOS::Nerion::Detail {

/**
 * @brief Accumulate emitter selection weights based on area and authored emissive power.
 * @param scene Geometry and material snapshots shared by all trace adapters.
 * @param stop Cancellation checked between groups of triangles.
 */
TraceEmitters::TraceEmitters(const TraceScene& scene, TraceStopToken stop) {
    double total{};
    for (std::size_t index = 0; index < scene.faces_.size(); ++index) {
        if ((index & 1023u) == 0 && stop.stop_requested()) {
            entries_.clear();
            return;
        }
        const auto& material = scene.draws_[scene.faces_[index].draw_].Material();
        const auto* settings = material.Lit() ? material.Surface() : nullptr;
        if (!settings || !(settings->emissive_intensity_ > 0)) {
            continue;
        }
        const auto tint      = settings->emissive_;
        const auto luminance = glm::dot(
            glm::max(glm::vec3{tint.r_, tint.g_, tint.b_}, glm::vec3{0}),
            glm::vec3{0.2126f, 0.7152f, 0.0722f});
        if (!(luminance > 0)) {
            continue;
        }
        const auto& p = scene.primitives_[index].positions_;
        const auto  area =
            0.5f * glm::length(glm::cross(glm::vec3{p[1] - p[0]}, glm::vec3{p[2] - p[0]}));
        const auto weight = double(area) * luminance * settings->emissive_intensity_;
        const auto next   = total + weight;
        if (next > total && std::isfinite(next)) {
            entries_.push_back({static_cast<std::uint32_t>(index), area, next});
            total = next;
        }
    }
}

/**
 * @brief Select an emitter by its power and fold a square sample onto the triangle.
 * @param random Three independent values in [0, 1).
 * @return Triangle and uniform barycentric coordinates.
 */
TraceHit TraceEmitters::Sample(glm::vec3 random) const noexcept {
    const auto weight = std::min(
        random.x * entries_.back().cumulative_, std::nextafter(entries_.back().cumulative_, 0.0));
    const auto entry   = std::ranges::upper_bound(entries_, weight, {}, &TraceEmitter::cumulative_);
    const auto reflect = random.y + random.z > 1;
    return {
        0, reflect ? 1 - random.y : random.y, reflect ? 1 - random.z : random.z, entry->triangle_};
}

/**
 * @brief Convert the selected triangle's area density through the usual solid-angle Jacobian.
 * @param scene Prepared triangles and oriented geometry normals.
 * @param hit Intersection at the light.
 * @param direction Direction from the source vertex to the light.
 * @return Solid-angle density including emitter selection probability.
 */
float TraceEmitters::Pdf(const TraceScene& scene, const TraceHit& hit, glm::vec3 direction)
    const noexcept {
    const auto found =
        std::ranges::lower_bound(entries_, hit.triangle_, {}, &TraceEmitter::triangle_);
    if (found == entries_.end() || found->triangle_ != hit.triangle_) {
        return 0;
    }
    const auto normal = scene.faces_[hit.triangle_].normal_;
    const auto cosine = std::abs(glm::dot(normal, direction));
    if (cosine <= 1e-8f) {
        return 0;
    }
    const auto previous = found == entries_.begin() ? 0.0 : (found - 1)->cumulative_;
    const auto areaPdf =
        (found->cumulative_ - previous) / (entries_.back().cumulative_ * found->area_);
    return static_cast<float>(areaPdf * double(hit.distance_) * hit.distance_ / cosine);
}

}  // namespace XOS::Nerion::Detail
