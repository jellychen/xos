/**
 * @file trace-occlusion.cc
 * @brief Resolve raycasts, ambient visibility and local normal smoothing on the CPU hierarchy.
 */

#include "trace-occlusion.h"

#include "trace-bvh.h"
#include "trace-closure-scratch.h"
#include "trace-random.h"
#include "trace-scene.h"

#include <glm/geometric.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <numbers>

namespace XOS::Nerion::Detail {
namespace {

/**
 * @brief Construct a stable tangent shared by hemisphere and three-axis disk sampling.
 * @param normal Unit geometric or shading normal.
 * @return Unit tangent including the case where the normal is parallel to the diagonal.
 */
[[nodiscard]] glm::vec3 ProbeTangent(glm::vec3 normal) noexcept {
    const auto axis =
        normal.x == normal.y && normal.y == normal.z ? glm::vec3{-1, 1, 1} : glm::vec3{1};
    return glm::normalize(glm::cross(axis, normal));
}

/**
 * @brief Obtain a smooth world normal without shading the intersected surface.
 * @param scene Captured world-space normals and topology.
 * @param hit Valid triangle index and barycentric coordinates.
 * @return Unflipped unit normal, falling back to the face for missing vertex normals.
 */
[[nodiscard]] glm::vec3 ProbeNormal(const TraceScene& scene, const TraceHit& hit) noexcept {
    /*
     * Mesh capture already accounts for deformation and mirrored transforms.
     * Raycast and Bevel orient the result at different stages of evaluation.
     */
    const auto& face     = scene.faces_[hit.triangle_];
    const auto& ids      = face.vertices_;
    const auto& vertices = scene.vertices_;
    const auto  smooth   = vertices[ids[0]].normal_ * (1.f - hit.u_ - hit.v_) +
                        vertices[ids[1]].normal_ * hit.u_ + vertices[ids[2]].normal_ * hit.v_;
    const float squared = glm::dot(smooth, smooth);
    return squared > 0.f && std::isfinite(squared) ? smooth / std::sqrt(squared) : face.normal_;
}

/**
 * @brief Invert the radial distribution of a planar cubic falloff on the unit disk.
 * @param sample Uniform fraction in the half-open unit interval.
 * @return Sampled distance from the disk center as a fraction of the support radius.
 */
[[nodiscard]] float CubicDiskRadius(float sample) noexcept {
    /*
     * The disk area contributes one power of radius, giving a radial
     * density of 20 x (1 - x)^3. Invert its integral with bounded Newton
     * steps, stopping when the residual is small or an endpoint is reached.
     */
    float x = 0.25f;
    for (unsigned step = 0; step < 10; ++step) {
        const float residual = x * x * (10.f + x * (-20.f + x * (15.f - 4.f * x))) - sample;
        const float tail     = 1.f - x;
        const float density  = 20.f * x * tail * tail * tail;
        if (std::abs(residual) < 1.e-6f || !(density > 0.f)) {
            break;
        }
        x = std::clamp(x - residual / density, 0.f, 1.f);
    }
    return x;
}

/**
 * @brief Accumulate one projected disk sample, including every retained local crossing.
 * @param receiver Borrowed endpoint fixing the scene, original triangle and sphere center.
 * @param frame Original geometric normal, tangent and bitangent in world space.
 * @param radius Positive finite support radius in scene units.
 * @param sample Two uniform fractions selecting the axis, angle and radial quantile.
 * @param state Independent reservoir stream shared across the chords.
 * @param sum Unnormalized weighted sum of world-space normals.
 */
void AccumulateBevel(
    const TraceOcclusion&           receiver,
    const std::array<glm::vec3, 3>& frame,
    float                           radius,
    glm::vec2                       sample,
    std::uint32_t&                  state,
    glm::vec3&                      sum) noexcept {
    /*
     * Allocate half the probability to projection along the geometric
     * normal and a quarter to each tangent. Reuse the fractional part of
     * the selected interval for azimuth, leaving sample Y for the radius.
     */
    const unsigned axis   = sample.x < 0.5f ? 0u : sample.x < 0.75f ? 1u : 2u;
    const float    turn   = axis == 0 ? 2.f * sample.x : 4.f * sample.x - float(axis + 1);
    const float    angle  = 2.f * std::numbers::pi_v<float> * turn;
    const float    disk   = radius * CubicDiskRadius(sample.y);
    const float    height = std::sqrt(std::max(0.f, radius * radius - disk * disk));
    if (!(height > 0.f) || !(disk < radius)) {
        return;
    }

    /*
     * Exchange the chosen axis with the normal, retaining both in-plane
     * directions. Start on the sphere and cross the entire chord, including
     * the receiver triangle. Use fixed storage regardless of mesh complexity.
     */
    const auto offset = frame[axis == 1 ? 0 : 1] * (disk * std::cos(angle)) +
                        frame[axis == 2 ? 0 : 2] * (disk * std::sin(angle));
    const auto     origin = receiver.position_ + frame[axis] * height + offset;
    const TraceRay ray{
        {      origin,          0.f},
        {-frame[axis], 2.f * height}
    };
    std::array<TraceHit, kTraceBevelCapacity> hits;
    const unsigned                            population = TraceBevelHits(
        receiver.scratch_.nodes_, receiver.scene_, ray, receiver.hit_.triangle_, state, hits);
    if (!population) {
        return;
    }

    /*
     * A retained hit represents population / count crossings. For the
     * three-axis power heuristic the selected density cancels once against
     * the sampling PDF. Both cubic kernels share their normalization factor.
     */
    const unsigned count      = std::min(population, kTraceBevelCapacity);
    const float    correction = float(population) / float(count);
    for (unsigned i = 0; i < count; ++i) {
        const auto& hit      = hits[i];
        const auto  point    = origin - frame[axis] * hit.distance_;
        const float distance = glm::length(point - receiver.position_);
        if (!(distance < radius)) {
            continue;
        }
        const auto  face      = receiver.scene_.faces_[hit.triangle_].normal_;
        const auto  densities = glm::abs(glm::vec3{
            0.5f * glm::dot(frame[0], face),
            0.25f * glm::dot(frame[1], face),
            0.25f * glm::dot(frame[2], face)});
        const float projected = densities[axis] / glm::dot(densities, densities);
        const float ratio     = (radius - distance) / (radius - disk);
        const float weight    = correction * projected * (ratio * ratio * ratio);
        sum += weight * ProbeNormal(receiver.scene_, hit);
    }
}

}  // namespace

/**
 * @brief Estimate a smooth normal from local geometry without modifying the surface.
 * @param context Endpoint borrowed from the current receiver or sampled emitter.
 * @param normal Oriented world shading normal used for an empty estimate.
 * @param geometric Oriented unit geometric normal defining the disk frame.
 * @param radius Cubic falloff support in world units.
 * @param samples Number of disk samples for the current path vertex.
 * @param front Whether the shading endpoint was hit from the front.
 * @return Complete oriented unit normal, or the supplied normal on a disabled or empty probe.
 */
glm::vec3 TraceOcclusion::Bevel(
    const void* context,
    glm::vec3   normal,
    glm::vec3   geometric,
    float       radius,
    unsigned    samples,
    bool        front) noexcept {
    /*
     * The sphere chord uses squared distances. Reject radii outside that
     * representable range and broad indirect paths before allocating work.
     */
    if (!context || !samples || !(radius > 0.f) || !std::isfinite(radius * radius) ||
        !(radius * radius > 0.f) || !(glm::dot(geometric, geometric) > 0.f)) {
        return normal;
    }
    const auto& receiver = *static_cast<const TraceOcclusion*>(context);
    const auto& path     = receiver.scratch_;
    if (path.minimum_pdf_ < 8.f || path.nodes_.empty() ||
        receiver.hit_.triangle_ >= receiver.scene_.faces_.size()) {
        return normal;
    }

    /*
     * Independent scalar lanes and material leaves can request the same
     * result. Keep this key local to the endpoint and its immutable path state.
     */
    auto& cache = receiver.bevel_;
    if (cache && cache->samples_ == samples && cache->radius_ == radius &&
        cache->geometric_ == geometric && cache->normal_ == normal && cache->front_ == front) {
        return cache->result_;
    }

    /*
     * Use separate low-discrepancy dimensions for the projected disks and a
     * private stream for reservoir replacement. Neither advances transport.
     */
    const auto       tangent = ProbeTangent(geometric);
    const std::array frame{geometric, tangent, glm::cross(geometric, tangent)};
    const unsigned   seed = path.pixel_seed_ ^ (path.bounces_ * 0x9e3779b9u);
    const glm::uvec2 shifts{Permute(seed ^ 0x64c6a40eu), Permute(seed ^ 0xd1b54a35u)};
    const unsigned   first = path.sample_ * samples;
    std::uint32_t    state = Permute(seed ^ path.sample_ ^ 0x92d68ca2u);
    glm::vec3        sum{};
    for (unsigned i = 0; i < samples; ++i) {
        const auto bits = ProceduralPair(first + i, shifts);
        const auto pair = glm::vec2{bits >> 8u} * 0x1p-24f;
        AccumulateBevel(receiver, frame, radius, pair, state, sum);
    }

    /*
     * Preserve each contributing face's authored orientation. Flip only
     * the completed average for a back-facing receiver, never the fallback.
     */
    const float squared = glm::dot(sum, sum);
    const auto  result  = squared > 0.f && std::isfinite(squared)
                              ? (front ? sum : -sum) / std::sqrt(squared)
                              : normal;
    cache.emplace(TraceBevel{normal, geometric, radius, samples, front, result});
    return result;
}

/**
 * @brief Evaluate all Raycast outputs once and select the requested scalar.
 * @param context Shading endpoint borrowed during synchronous graph execution, or null.
 * @param position World-space start before applying any integrator ray offsets.
 * @param direction Unnormalized world-space displacement per unit ray parameter.
 * @param distance Inclusive upper ray parameter. Nonpositive values produce a miss.
 * @param output Hit, self hit, distance or normal XYZ, numbered zero through five.
 * @param onlyLocal Limit the nearest hit to this object placement.
 * @return Selected channel, preserving the supplied distance on a miss.
 */
float TraceOcclusion::Raycast(
    const void* context,
    glm::vec3   position,
    glm::vec3   direction,
    float       distance,
    unsigned    output,
    bool        onlyLocal) noexcept {
    /*
     * Detached evaluations have no geometry. Preserve the input parameter
     * even for a nonpositive distance, as required by the distance socket.
     */
    if (!context || !(distance > 0.f) || direction == glm::vec3{}) {
        return output == 2 ? distance : 0.f;
    }

    /*
     * Scalar outputs can be consumed by different branches of one graph.
     * The query includes its exact origin and direction, but never the
     * selected output. The cached miss is just as reusable as a crossing.
     */
    const auto& receiver = *static_cast<const TraceOcclusion*>(context);
    auto&       cache    = receiver.raycast_;
    if (cache && cache->position_ == position && cache->direction_ == direction &&
        cache->distance_ == distance && cache->only_local_ == onlyLocal) {
        return cache->Read(output);
    }
    auto&       result = cache.emplace(TraceRaycast{position, direction, distance, onlyLocal});
    const auto& scene  = receiver.scene_;
    const auto  nodes  = receiver.scratch_.nodes_;
    const auto  source = receiver.hit_.triangle_;
    if (nodes.empty() || source >= scene.faces_.size()) {
        return result.Read(output);
    }

    /*
     * A custom origin is allowed to hit the receiver itself, even from
     * arbitrarily close range. Do not apply the hemisphere probe's bias.
     */
    const TraceRay ray{
        { position,      0.f},
        {direction, distance}
    };
    const auto hit = TraceRaycastHit(
        nodes, scene, ray, source, onlyLocal, position == receiver.position_, result.self_hit_);
    if (hit.triangle_ == TraceHit::miss_) {
        return result.Read(output);
    }

    /*
     * Use the geometric face to choose the incident side, then flip the
     * interpolated normal with that face. Missing smooth normals fall back
     * to the original geometric normal without evaluating the hit material.
     */
    const auto& face     = scene.faces_[hit.triangle_];
    const auto  normal   = ProbeNormal(scene, hit);
    result.hit_distance_ = hit.distance_;
    result.normal_       = glm::dot(face.normal_, direction) > 0.f ? -normal : normal;
    return result.Read(output);
}

/**
 * @brief Estimate accessibility using independently scrambled per-path disk samples.
 * @param context Current surface or mesh-light endpoint borrowed from the SVM caller.
 * @param normal Unflipped world-space unit normal, or zero for a degenerate input.
 * @param distance World-space upper bound for the visibility rays.
 * @param settings Sample count in bits 0..7, inside in bit 8 and local in bit 9.
 * @return The proportion of probes escaping the interval.
 */
float TraceOcclusion::Evaluate(
    const void* context,
    glm::vec3   normal,
    float       distance,
    unsigned    settings) noexcept {
    /*
     * A graph may be evaluated without acceleration data. Such evaluations
     * preserve the input color and cannot consult another render's geometry.
     */
    const unsigned count = settings & 255u;
    if (!context || !count || !(distance > 0.f) || !(glm::dot(normal, normal) > 0.f)) {
        return 1.f;
    }
    const auto& receiver = *static_cast<const TraceOcclusion*>(context);
    const auto& sample   = receiver.scratch_;
    if (sample.nodes_.empty()) {
        return 1.f;
    }
    if (receiver.settings_ == settings && receiver.distance_ == distance &&
        receiver.normal_ == normal) {
        return receiver.visibility_;
    }

    /*
     * Preserve the same frame orientation for custom normals and the ordinary
     * shading normal. The alternate diagonal also covers an equal-component axis.
     */
    const auto n         = (settings & 256u) ? -normal : normal;
    const bool local     = (settings & 512u) != 0;
    const auto tangent   = ProbeTangent(n);
    const auto bitangent = glm::cross(n, tangent);

    /*
     * At a shared edge the adjacent triangle can intersect the rounded
     * origin even after excluding the source. Reject only the near interval
     * and cap its length relative to the radius for small, distant probes.
     */
    const auto  extent  = glm::abs(receiver.position_);
    const float scale   = std::max({extent.x, extent.y, extent.z, distance});
    const float minimum = std::min(distance * 0x1p-14f, scale * 0x1p-21f);

    /*
     * Give each pixel and bounce a separate pair of dimensions. Consecutive
     * samples consume disjoint branches without advancing the transport stream.
     */
    const unsigned   seed = sample.pixel_seed_ ^ (sample.bounces_ * 0x9e3779b9u);
    const glm::uvec2 shifts{Permute(seed ^ 0x94d32ad1u), Permute(seed ^ 0xe41c6a07u)};
    const unsigned   first   = sample.sample_ * count;
    unsigned         visible = 0;
    for (unsigned i = 0; i < count; ++i) {
        /*
         * Orthographic projection of a uniform disk gives the desired cosine
         * distribution. Exclude the exact primitive to retain close blockers.
         */
        const auto     bits      = ProceduralPair(first + i, shifts);
        const auto     square    = glm::vec2{bits >> 8u} * 0x1p-23f - 1.f;
        const auto     polar     = ConcentricDiskPolar(square);
        const auto     disk      = polar.x * glm::vec2{std::cos(polar.y), std::sin(polar.y)};
        const float    height    = std::sqrt(std::max(0.f, 1.f - glm::dot(disk, disk)));
        const auto     direction = tangent * disk.x + bitangent * disk.y + n * height;
        const TraceRay ray{
            {receiver.position_,  minimum},
            {         direction, distance}
        };
        visible +=
            !TraceOccluded(sample.nodes_, receiver.scene_, ray, receiver.hit_.triangle_, local);
    }

    /*
     * Independent weight and color programs can read the same node during
     * this call. Store the complete key and discard it with the endpoint.
     */
    receiver.settings_   = settings;
    receiver.normal_     = normal;
    receiver.distance_   = distance;
    receiver.visibility_ = float(visible) / float(count);
    return receiver.visibility_;
}

}  // namespace XOS::Nerion::Detail
