/**
 * @file trace-emitters.cc
 * @brief Build and sample world-space emissive mesh lights.
 */

#include "trace-emitters.h"

#include <glm/geometric.hpp>

#include <algorithm>
#include <cmath>

namespace XOS::Nerion::Detail {

namespace {

/**
 * @brief Detect a single axis-aligned sheet with no off-plane scattering events.
 * @param scene Prepared world triangles including all potential receivers.
 * @param stop Cancellation token borrowed during distribution construction.
 * @return True if the distribution can be omitted or construction was cancelled.
 * @pre At least one triangle has positive emission and area.
 */
[[nodiscard]] bool SkipPlanarEmitters(
    const TraceScene&     scene,
    const TraceStopToken& stop) noexcept {
    /*
     * Equal coordinates are an exact certificate of zero projected area.
     * Leave even a one-ULP gap intact. Most meshes rule out all three axes
     * within the first few vertices, before any material lookups.
     */
    const auto& origin = scene.primitives_.front().positions_.front();
    bool        flatX = true, flatY = true, flatZ = true;
    for (std::size_t index = 0; index < scene.primitives_.size(); ++index) {
        if ((index & 1023u) == 0 && stop.stop_requested()) {
            return true;
        }
        for (const auto& point : scene.primitives_[index].positions_) {
            flatX = flatX && point.x == origin.x;
            flatY = flatY && point.y == origin.y;
            flatZ = flatZ && point.z == origin.z;
        }
        if (!flatX && !flatY && !flatZ) {
            return false;
        }
    }

    /*
     * A boundary can start a medium with receivers away from the sheet.
     * Keep its lighting strategy even when the volume itself emits no light.
     */
    for (const auto& draw : scene.draws_) {
        const auto* surface = draw.Material().Standard();
        if (surface && surface->has_volume_) {
            return false;
        }
    }
    return true;
}

}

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
            /*
             * Run the geometric test only once, on the first eligible light.
             * Camera and continuation hits still evaluate material emission.
             */
            if (entries_.empty() && SkipPlanarEmitters(scene, stop)) {
                return;
            }
            entries_.push_back({static_cast<std::uint32_t>(index), area, next});
            total = next;
        }
    }
}

namespace {

/**
 * @brief Evaluate the angular size of a nearby emitter and optionally sample it.
 * @param a First world vertex relative to the receiver.
 * @param b Second relative vertex.
 * @param c Third relative vertex.
 * @param normal Unit geometric normal of the triangle.
 * @param point Optional unit square variates replaced by barycentrics on success.
 * @return Subtended steradians or zero for the area sampling branch.
 */
float ProjectEmitter(
    glm::vec3  a,
    glm::vec3  b,
    glm::vec3  c,
    glm::vec3  normal,
    glm::vec2* point) noexcept {
    /*
     * Match the size test in the reverse PDF. Very thin projections are
     * better conditioned in area measure, regardless of the viewing side.
     */
    const auto  squared = [](glm::vec3 v) { return glm::dot(v, v); };
    const float extent  = std::max({squared(b - a), squared(c - b), squared(a - c)});
    const float plane   = glm::dot(a, normal);
    if (plane * plane >= extent || plane * plane <= extent * 1.e-14f) {
        return 0.f;
    }
    const auto  x = glm::normalize(a), y = glm::normalize(b), z = glm::normalize(c);
    const auto  tangent = z - x * glm::dot(z, x);
    const float triple  = std::abs(glm::dot(x, glm::cross(y, z)));
    const float denom   = 1.f + glm::dot(x, y) + glm::dot(y, z) + glm::dot(z, x);
    if (!(triple > 1.e-7f)) {
        return 0.f;
    }
    const float omega = 2.f * std::atan2(triple, denom);
    if (!point || !(omega > 1.e-5f)) {
        return omega > 1.e-5f ? omega : 0.f;
    }

    /*
     * Invert the solid angle of the partial spherical triangle (X,Y,Q)
     * along the minor arc XZ. Solve for tan(theta/2) as a ratio, keeping
     * its numerator and denominator separate near a right angle.
     */
    const float halfArea = 0.5f * point->x * omega;
    const float sine     = std::sin(halfArea);
    const float u        = sine * (1.f + glm::dot(x, y));
    const float v        = std::cos(halfArea) * triple - sine * glm::dot(y, tangent);
    const float square   = u * u * squared(tangent);
    const float length   = v * v + square;
    const auto  q = length > 0 ? ((v * v - square) * x + (2.f * u * v) * tangent) / length : x;

    /*
     * A uniform cosine on YQ samples its spherical strip. Homogeneous
     * barycentrics recover the planar texture coordinates without a BVH query.
     */
    const float cosine = std::clamp(glm::dot(q, y), -1.f, 1.f);
    const float t      = 1.f - point->y * (1.f - cosine);
    const auto  edge   = q - cosine * y;
    const auto  ray =
        y * t + edge * std::sqrt(std::max(0.f, 1.f - t * t) / std::max(squared(edge), 1.e-30f));
    const auto weights = glm::abs(glm::vec3{
        glm::dot(ray, glm::cross(b, c)),
        glm::dot(ray, glm::cross(c, a)),
        glm::dot(ray, glm::cross(a, b))});
    const auto total   = weights.x + weights.y + weights.z;
    *point             = total > 0 ? glm::vec2{weights.y, weights.z} / total : glm::vec2{0.f};
    return omega;
}

/**
 * @brief Convert a selection probability into a density per steradian.
 * @param probability Probability of the selected emitter triangle.
 * @param area World-space triangle area.
 * @param angle Solid angle, or zero when sampling area.
 * @param distance Length of the segment to the light.
 * @param cosine Absolute projected light normal.
 * @return Forward or reverse MIS density, zero at a grazing singularity.
 */
float EmitterDensity(
    double probability,
    float  area,
    float  angle,
    float  distance,
    float  cosine) noexcept {
    if (!(cosine > 1.e-8f)) {
        return 0.f;
    }
    return static_cast<float>(
        angle > 0 ? probability / angle
                  : probability * distance * distance / (double(area) * cosine));
}

}

/**
 * @brief Select a light once and compute its exact sampling density alongside the hit.
 * @param scene Captured triangles in the same order as the distribution.
 * @param origin Shaded world point.
 * @param random Unit variates for the selection and projected triangle.
 * @param direction Receives the normalized direction for valid segments.
 * @param pdf Receives the combined density, zero on failure.
 * @return Triangle and planar coordinates for emission and coverage evaluation.
 */
TraceHit TraceEmitters::Sample(
    const TraceScene& scene,
    glm::vec3         origin,
    glm::vec3         random,
    glm::vec3&        direction,
    float&            pdf) const noexcept {
    const auto  total  = entries_.back().cumulative_;
    const auto  weight = std::min(random.x * total, std::nextafter(total, 0.0));
    const auto  entry  = std::ranges::upper_bound(entries_, weight, {}, &TraceEmitter::cumulative_);
    const auto  previous = entry == entries_.begin() ? 0.0 : (entry - 1)->cumulative_;
    const auto& p        = scene.primitives_[entry->triangle_].positions_;
    const auto  normal   = scene.faces_[entry->triangle_].normal_;
    const auto  a = glm::vec3{p[0]} - origin, b = glm::vec3{p[1]} - origin,
               c = glm::vec3{p[2]} - origin;
    glm::vec2  point{random.y, random.z};
    const auto angle = ProjectEmitter(a, b, c, normal, &point);
    if (angle == 0.f) {
        /*
         * Split the unit square along its diagonal with continuous coordinates.
         */
        const float half = 0.5f * std::min(point.x, point.y);
        point -= glm::vec2{half};
    }
    const auto  offset   = a * (1.f - point.x - point.y) + b * point.x + c * point.y;
    const float distance = glm::length(offset);
    if (!(distance > 1.e-6f && std::isfinite(distance))) {
        pdf = 0;
        return {};
    }
    direction = offset / distance;
    pdf       = EmitterDensity(
        (entry->cumulative_ - previous) / total,
        entry->area_,
        angle,
        distance,
        std::abs(glm::dot(normal, direction)));
    return {distance, point.x, point.y, entry->triangle_};
}

/**
 * @brief Evaluate the matching projected density for an emitter reached by BSDF sampling.
 * @param scene Geometry used for the original distribution.
 * @param hit Emissive primitive and its distance from the previous vertex.
 * @param origin Previous world vertex.
 * @param direction Unit ray direction toward the emitter.
 * @return Complete directional density including the emitter selection probability.
 */
float TraceEmitters::Pdf(
    const TraceScene& scene,
    const TraceHit&   hit,
    glm::vec3         origin,
    glm::vec3         direction) const noexcept {
    const auto found =
        std::ranges::lower_bound(entries_, hit.triangle_, {}, &TraceEmitter::triangle_);
    if (found == entries_.end() || found->triangle_ != hit.triangle_) {
        return 0;
    }
    const auto  normal = scene.faces_[hit.triangle_].normal_;
    const auto& p      = scene.primitives_[hit.triangle_].positions_;
    const auto  angle  = ProjectEmitter(
        glm::vec3{p[0]} - origin,
        glm::vec3{p[1]} - origin,
        glm::vec3{p[2]} - origin,
        normal,
        nullptr);
    const auto previous    = found == entries_.begin() ? 0.0 : (found - 1)->cumulative_;
    const auto probability = (found->cumulative_ - previous) / entries_.back().cumulative_;
    return EmitterDensity(
        probability, found->area_, angle, hit.distance_, std::abs(glm::dot(normal, direction)));
}

}  // namespace XOS::Nerion::Detail
