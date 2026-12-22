/**
 * @file trace-integrator.cc
 * @brief Trace coherent batches of paths, with NEE, MIS and independent pixel sampling.
 */

#include "trace-integrator.h"

#include "trace-adaptive-sampling.h"
#include "trace-bsdf.h"
#include "trace-closure-scratch.h"
#include "trace-environment.h"
#include "trace-exception.h"
#include "../scene/image-sampler.h"
#include "../svm/geometry-fields.h"
#include "trace-tile-plan.h"
#include "../core/parallel-work.h"

#include <glm/geometric.hpp>
#include <glm/integer.hpp>
#include <glm/vector_relational.hpp>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <exception>
#include <mutex>
#include <numbers>
#include <numeric>
#if defined(NXR_RENDER_NERION_PARALLEL)
#include <oneapi/tbb/enumerable_thread_specific.h>
#endif
#if !NXR_RENDER_TRACER_COOPERATIVE
#include <thread>
#endif

namespace XOS::Nerion::Detail {
namespace {

/**
 * @brief Read incident radiance without a texture round trip for a constant environment.
 * @param scene Frozen inputs with an active IBL.
 * @param direction Incoming world-space direction.
 * @return Linear radiance before intensity, visibility and sampling weights.
 */
glm::vec3 IncidentRadiance(const TraceScene& scene, const glm::vec3& direction) noexcept {
    if (scene.uniform_environment_) {
        return *scene.uniform_environment_;
    }
    return SampleEnvironmentAtlas(*scene.environment_, direction, scene.environment_rotation_);
}

/**
 * @brief GPU pixel tile size and a smaller independent CPU scheduling unit.
 */
constexpr std::size_t kGpuTile = 8192, kCpuTile = 256;

/**
 * @brief Limit simultaneously resident host path states when the GPU only traces intersections.
 */
constexpr std::size_t kHostQueryPaths = 65536;

/**
 * @brief Retain the transport state for one sample while its rays are batched.
 */
struct TracePath {
    /**
     * @brief Current ray interval and pending next-event visibility ray.
     */
    TraceRay ray_{}, shadow_{};

    /**
     * @brief Accumulated radiance, path weight, pending direct light and active medium absorption.
     */
    glm::vec3 radiance_{}, throughput_{1}, direct_{}, absorption_{};

    /**
     * @brief First visible surface features for optional edge-preserving denoising.
     */
    glm::vec3 albedo_{}, normal_{};

    /**
     * @brief Camera shadow matte waiting for its visibility ray.
     */
    bool shadow_catcher_{};

    /**
     * @brief Primitive forming the current visibility ray's emissive endpoint, if any.
     */
    std::uint32_t light_triangle_{TraceHit::miss_};

    /**
     * @brief PRNG state specific to the pixel and sample.
     */
    std::uint32_t random_{};

    /**
     * @brief Absolute sample and per-pixel scramble independent of tile and dispatch boundaries.
     */
    std::uint32_t sample_{}, pixel_seed_{};

    /**
     * @brief Number of scattering events and preceding directional density for MIS.
     */
    unsigned bounces_{};
    float    scattering_pdf_{};
    float    minimum_pdf_{std::numeric_limits<float>::infinity()};

    /**
     * @brief Scattering history of this sample, independent of visibility retries.
     */
    LightPathState light_path_{};

    /**
     * @brief Light selection at the preceding scatter, retained for emitter and environment MIS.
     */
    unsigned previous_light_count_{};
    bool     previous_environment_nee_{};

    /**
     * @brief Primary coverage and whether the path still has an outgoing query.
     */
    float coverage_{};
    bool  active_{true};
};

/**
 * @brief Permute a 32-bit value using the transport RNG's PCG output transform.
 * @param value Integer state or a seeded pixel identifier.
 * @return Scrambled 32-bit value.
 */
std::uint32_t Permute(std::uint32_t value) noexcept {
    const auto mixed = ((value >> ((value >> 28u) + 4u)) ^ value) * 277803737u;
    return (mixed >> 22u) ^ mixed;
}

/**
 * @brief Draw a uniform float from a permuted congruential stream.
 * @param state Path's evolving integer state.
 * @return Uniform value in [0, 1).
 */
float Random(std::uint32_t& state) noexcept {
    state = state * 747796405u + 2891336453u;
    return static_cast<float>(Permute(state) >> 8u) * 0x1p-24f;
}

/**
 * @brief Generate independent uniforms for a mixture selector and two angular dimensions.
 * @param state Path PRNG state.
 * @return Three samples in [0, 1).
 */
glm::vec3 RandomTriple(std::uint32_t& state) noexcept {
    return {Random(state), Random(state), Random(state)};
}

/**
 * @brief Rotate a low-discrepancy sequence on the first scattering disk and lobe selector.
 * @param path Sampling coordinates and evolving RNG for later scattering events.
 * @return Lobe, azimuth and squared radius in the unit cube.
 */
glm::vec3 ScatterVariates(TracePath& path) noexcept {
    if (path.bounces_ > 1) {
        return RandomTriple(path.random_);
    }
    const auto coordinate = [&](unsigned salt, unsigned increment) {
        const auto bits = Permute(path.pixel_seed_ ^ salt) + path.sample_ * increment;
        return float(bits >> 8u) * 0x1p-24f;
    };
    if (path.bounces_ == 1) {
        return {coordinate(0x94d049bbu, 0x6a09e667u), Random(path.random_), Random(path.random_)};
    }
    // R2 increments stratify the two angular coordinates jointly.
    return {
        coordinate(0xe7037ed1u, 0x9e3779b9u),
        coordinate(0x76d83af5u, 0xc13fa9a9u),
        coordinate(0x1b56c4e9u, 0x91e10da5u)};
}

/**
 * @brief Evaluate both coordinates of a scrambled Sobol sequence without a lookup table.
 * @param sample Absolute sample index.
 * @param shifts Independent per-pixel offsets for the two coordinates.
 * @return Fixed-point fractions for pixel and lens placement.
 */
glm::uvec2 ProceduralPair(unsigned sample, glm::uvec2 shifts) noexcept {
    /*
     * Fold the binary Pascal matrix for dimension two. Odd multipliers
     * permute the strata while preserving every power-of-two prefix.
     */
    auto row = sample;
    row ^= row >> 16u;
    row ^= (row >> 8u) & 0x00ff00ffu;
    row ^= (row >> 4u) & 0x0f0f0f0fu;
    row ^= (row >> 2u) & 0x33333333u;
    row ^= (row >> 1u) & 0x55555555u;
    return {
        glm::bitfieldReverse(sample * 0x9e3779b9u + shifts.x),
        glm::bitfieldReverse(row * 0x85ebca6bu + shifts.y)};
}

/**
 * @brief Generate a scrambled Sobol primary ray respecting the camera depth interval.
 * @param scene Captured camera and crop bounds.
 * @param size Output image dimensions.
 * @param pixel Pixel offset in top-down row-major order.
 * @param sample Absolute sample index.
 * @param filter Pixel sequence and shuffle key.
 * @param pupil Independent sampling sequence for the physical aperture.
 * @param state Path receiving the optional camera differential.
 * @return Primary world ray.
 */
TraceRay CameraRay(
    const TraceScene& scene,
    PixelSize         size,
    unsigned          pixel,
    unsigned          sample,
    glm::uvec2        filter,
    glm::uvec2        pupil,
    LightPathState&   state) noexcept {
    /*
     * Sample in bottom-up camera space and convert back to the output row order.
     * Avoid ties between neighboring primitives at representable pixel edges.
     */
    const auto samplePixel = [](unsigned coordinate, float offset, int extent) {
        const auto first = std::nextafter(float(coordinate), float(coordinate + 1));
        const auto last  = std::nextafter(float(coordinate + 1), 0.f);
        return std::clamp(float(coordinate) + offset, first, last) / float(extent);
    };
    glm::uvec2 bits{};
    glm::vec2  jitter;
    if (scene.film_.Procedural()) {
        bits   = ProceduralPair(sample, filter);
        jitter = glm::vec2{bits >> 8u} * 0x1p-24f;
    } else {
        jitter   = scene.film_.Point(filter, sample, false);
        jitter.y = 1.f - jitter.y;
    }
    const auto x      = samplePixel(pixel % size.width_, jitter.x, size.width_);
    const auto y      = samplePixel(pixel / size.width_, jitter.y, size.height_);
    const auto offset = scene.right_ * glm::mix(scene.bounds_[0], scene.bounds_[1], x) +
                        scene.up_ * glm::mix(scene.bounds_[3], scene.bounds_[2], y);
    /*
     * Carry a compact ray differential only for scenes requesting edge widths.
     * A pinhole's angular footprint comes from its two neighboring film samples
     * before the lens shifts the ray. Parallel rays have a fixed footprint.
     */
    if (scene.geometry_fields_ & kWireframeField) {
        if (scene.orthographic_) {
            state.footprint_ = std::abs(scene.film_step_.x);
        } else {
            const auto film   = scene.forward_ * scene.near_ + offset;
            const auto center = glm::normalize(film);
            state.spread_ =
                0.5f *
                (glm::length(glm::normalize(film + scene.right_ * scene.film_step_.x) - center) +
                 glm::length(glm::normalize(film + scene.up_ * scene.film_step_.y) - center));
        }
    }
    if (scene.orthographic_) {
        return {
            {scene.eye_ + offset, scene.near_},
            {     scene.forward_,  scene.far_}
        };
    }
    /*
     * Draw independently of the pixel jitter and bounce sequence. Shifting the near-plane
     * target keeps the focal plane flat, including asymmetric and cropped projections.
     */
    auto origin = scene.eye_;
    auto target = scene.forward_ * scene.near_ + offset;
    if (scene.lens_.x > 0) {
        /*
         * Map a square to concentric disks. Signed radii keep the four quadrants continuous,
         * so adjacent stratified lens samples do not collapse near the centre.
         */
        const auto square =
            scene.film_.Procedural()
                ? glm::vec2{float(Permute(bits.x ^ 0xb5297a4du) >> 8u), float(Permute(bits.y ^ 0x1b56c4e9u) >> 8u)} *
                          0x1p-23f -
                      1.f
                : scene.film_.Point(pupil, sample, true) * 2.f - 1.f;
        const float u          = square.x;
        const float v          = square.y;
        const bool  horizontal = std::abs(u) >= std::abs(v);
        const float major      = horizontal ? u : v;
        const float slope      = major == 0 ? 0 : (horizontal ? v : u) / major;
        const float angle      = (horizontal ? slope : 2 - slope) * (std::numbers::pi_v<float> / 4);
        const float radius     = scene.lens_.x * major;
        const auto  shift = radius * (std::cos(angle) * scene.right_ + std::sin(angle) * scene.up_);
        origin += shift;
        target -= shift * (scene.near_ / scene.lens_.y);
    }
    const auto direction = glm::normalize(target);
    const auto cosine    = glm::dot(direction, scene.forward_);
    return {
        {   origin, scene.near_ / cosine},
        {direction,  scene.far_ / cosine}
    };
}

/**
 * @brief Construct a surface ray with a scale-sensitive offset along the geometric normal.
 * @param surface Shading hit used as the ray origin.
 * @param direction Unit outgoing query direction.
 * @param limit Upper query distance.
 * @return Offset world ray with the correct normal sign for transmission.
 */
TraceRay SpawnRay(const TraceSurface& surface, glm::vec3 direction, float limit) noexcept {
    const auto point   = surface.position_;
    const auto largest = std::max({std::abs(point.x), std::abs(point.y), std::abs(point.z)});
    const auto bias    = std::max(1e-6f, largest * 6 * std::numeric_limits<float>::epsilon());
    const auto sign    = glm::dot(surface.geometric_, direction) < 0 ? -1.0f : 1.0f;
    return {
        {point + sign * bias * surface.geometric_,            0},
        {                               direction, limit - bias}
    };
}

/**
 * @brief Return a normalized balance weight using the power heuristic.
 * @param first Density of the strategy that generated the direction.
 * @param other Density of the alternative strategy.
 * @return Relative weight for the generating strategy.
 */
float MisWeight(float first, float other) noexcept {
    if (!(other > 0)) {
        return 1;
    }
    const auto ratio = other / first;
    return 1 / (1 + ratio * ratio);
}

/**
 * @brief Apply Beer-Lambert attenuation to a finite or unbounded segment.
 * @param absorption RGB extinction coefficient per world unit.
 * @param distance Segment length in world units.
 * @return RGB fraction surviving the segment.
 */
glm::vec3 TraceTransmittance(glm::vec3 absorption, float distance) noexcept {
    if (!(absorption.x > 0 || absorption.y > 0 || absorption.z > 0)) {
        return glm::vec3{1};
    }
    if (std::isfinite(distance)) {
        return glm::exp(-absorption * distance);
    }
    return {float(absorption.x == 0), float(absorption.y == 0), float(absorption.z == 0)};
}

/**
 * @brief Evaluate unoccluded ambient, hemisphere and probe terms from Nerion's SH coefficients.
 * @param lighting Packed lighting input.
 * @param normal World-space shading normal.
 * @return Nonnegative indirect diffuse irradiance.
 */
glm::vec3 AmbientIrradiance(const SceneLighting& lighting, glm::vec3 normal) noexcept {
    auto ambient = glm::vec3{lighting.ambient_};
    if (lighting.ambient_.w >= 1) {
        for (unsigned i = 0; i < 3; ++i) {
            ambient += glm::vec3{lighting.diffuse_gradient_[i]} * normal[i];
        }
    }
    if (lighting.ambient_.w >= 2) {
        const auto [x, y, z] = std::array{normal.x, normal.y, normal.z};
        const std::array basis{x * y, y * z, z * z, x * z, x * x - y * y};
        for (unsigned i = 0; i < basis.size(); ++i) {
            ambient += glm::vec3{lighting.diffuse_curvature_[i]} * basis[i];
        }
    }
    return glm::max(ambient, glm::vec3{0});
}

/**
 * @brief Return the number of explicit sampling choices for a hit.
 * @param lighting Packed analytic lights.
 * @param sampleEnvironment Whether the current surface explicitly samples environment light.
 * @param emitters Mesh light sampling distribution.
 * @return Count of analytic lights and available environment and mesh sampling strategies.
 */
unsigned LightCount(
    const SceneLighting& lighting,
    bool                 sampleEnvironment,
    const TraceEmitters& emitters) noexcept {
    return static_cast<unsigned>(lighting.camera_.w) +
           static_cast<unsigned>(lighting.environment_.w) + unsigned(sampleEnvironment) +
           unsigned(emitters.Available());
}

/**
 * @brief Sample Nerion's toon ramp from the signed alignment of a punctual light.
 * @param surface Banded diffuse material with an optional gradient texture.
 * @param direction Direction toward the analytic light.
 * @return Artistic, cosine-weighted diffuse response.
 */
glm::vec3 EvaluateToonLight(const TraceSurface& surface, glm::vec3 direction) noexcept {
    const auto coordinate =
        std::clamp(0.5f + 0.5f * glm::dot(surface.normal_, direction), 0.0f, 1.0f);
    const auto ramp = surface.toon_gradient_
                          ? SampleMaterialTexture(*surface.toon_gradient_, {coordinate, 0}).r
                          : 0.7f + 0.3f * glm::smoothstep(0.7f - 1e-6f, 0.7f + 1e-6f, coordinate);
    return surface.color_ * (std::max(ramp, 0.0f) / std::numbers::pi_v<float>);
}

/**
 * @brief Evaluate all continuous lobes for a direction generated by either MIS strategy.
 * @param surface Single closure when the mixture is empty.
 * @param lobes Independent scattering proposals with normalized probabilities.
 * @param view Unit vector toward the previous vertex.
 * @param direction Direction to evaluate.
 * @param pdf Receives the probability density of the full mixture.
 * @return Total weighted BSDF times the absolute local cosine.
 */
glm::vec3 EvaluateMixture(
    const TraceSurface&        surface,
    std::span<const TraceLobe> lobes,
    glm::vec3                  view,
    glm::vec3                  direction,
    float&                     pdf) noexcept {
    if (lobes.empty()) {
        return EvaluateTraceScattering(surface, view, direction, pdf);
    }
    glm::vec3 response{};
    pdf = 0;
    for (const auto& lobe : lobes) {
        float density{};
        response += lobe.weight_ * EvaluateTraceScattering(lobe.surface_, view, direction, density);
        pdf += lobe.probability_ * density;
    }
    return response;
}

/**
 * @brief Sample one explicit emitter and queue a visibility ray with its weighted contribution.
 * @param scene Prepared light data and textures.
 * @param environment Environment importance distribution.
 * @param emitters Emissive mesh importance distribution.
 * @param surface Scattering point.
 * @param view Direction toward the preceding path point.
 * @param canBounce Whether a competing BSDF sample will be generated.
 * @param path Current transport state.
 * @param scratch Worker lobe storage, also used for sampled light masks.
 * @throws std::bad_alloc When a light has more masks than previous vertices.
 */
void SampleDirect(
    const TraceScene&       scene,
    const TraceEnvironment& environment,
    const TraceEmitters&    emitters,
    const TraceSurface&     surface,
    glm::vec3               view,
    bool                    canBounce,
    TracePath&              path,
    TraceClosureScratch&    scratch) {
    path.light_triangle_ = TraceHit::miss_;
    const auto& lights   = scene.lighting_;
    const auto  punctual = static_cast<unsigned>(lights.camera_.w);
    // A continuing BSDF path already samples a constant sky, including glossy transmission.
    const auto sampleEnvironment =
        environment.Available() && (!environment.Uniform() || !canBounce);
    const auto count = LightCount(lights, sampleEnvironment, emitters);
    if (canBounce) {
        path.previous_light_count_     = count;
        path.previous_environment_nee_ = sampleEnvironment;
    }
    if (!count) {
        return;
    }
    unsigned index{};
    if (count > 1) {
        // Rotate each group independently so the light choice cannot lock to one subpixel.
        const auto shift = Permute(
            path.pixel_seed_ ^ ((path.bounces_ + 1u) * 0xa511e9b3u) ^
            ((path.sample_ >> 4u) * 0x68bc21ebu));
        const auto sequence =
            glm::bitfieldReverse(path.sample_ ^ (path.sample_ >> 1u) ^ (path.sample_ >> 2u));
        const auto selector = surface.shadow_catcher_ ? Random(path.random_)
                                                      : float((shift ^ sequence) >> 8u) * 0x1p-24f;
        index               = std::min(static_cast<unsigned>(selector * count), count - 1);
    }
    glm::vec3  direction{}, energy{};
    float      distance      = std::numeric_limits<float>::infinity();
    float      solidAnglePdf = 0;
    const auto analyticCount = punctual + static_cast<unsigned>(lights.environment_.w);
    if (emitters.Available() && index == count - 1) {
        const auto hit = emitters.Sample(
            scene, surface.position_, RandomTriple(path.random_), direction, solidAnglePdf);
        distance = hit.distance_;
        if (!(solidAnglePdf > 0)) {
            return;
        }
        const TraceRay ray{
            {surface.position_,        0},
            {        direction, distance}
        };
        const auto coverage = TraceCoverage(scene, ray, hit);
        energy = EvaluateTraceEmission(scene, hit, -direction, path.light_path_, scratch) *
                 (coverage / solidAnglePdf);
        path.light_triangle_ = hit.triangle_;
    } else if (index == analyticCount && sampleEnvironment) {
        direction     = environment.Sample(RandomTriple(path.random_));
        solidAnglePdf = environment.Pdf(direction);
        if (!(solidAnglePdf > 0)) {
            return;
        }
        energy =
            IncidentRadiance(scene, direction) * (scene.environment_intensity_ / solidAnglePdf);
    } else if (index < punctual && lights.lights_[index].w < 0) {
        direction = glm::vec3{lights.lights_[index]};
        energy    = glm::vec3{lights.energy_[index]};
    } else {
        const bool rectangle = index >= punctual;
        const auto slot     = rectangle ? SceneLighting::capacity_ - 1 - (index - punctual) : index;
        const auto location = lights.lights_[slot];
        const auto tint     = lights.energy_[slot];
        const auto cone     = lights.cones_[slot];
        auto       point    = glm::vec3{location};
        const glm::vec3 width{location.w, tint.w, cone.w};
        const auto      height = glm::vec3{cone};
        if (rectangle) {
            const auto u = Random(path.random_) * 2 - 1;
            const auto v = Random(path.random_) * 2 - 1;
            point += u * width + v * height;
        }
        const auto offset = point - surface.position_;
        distance          = glm::length(offset);
        if (!(distance > 1e-6f && std::isfinite(distance))) {
            return;
        }
        direction = offset / distance;
        energy    = glm::vec3{tint};
        if (rectangle) {
            // The half-axes cross toward local +Z, opposite the emitting face's normal.
            const auto projected = glm::dot(direction, glm::cross(width, height));
            if (!(projected > 0)) {
                return;
            }
            energy *= 4 * projected / (distance * distance);
        } else {
            if (location.w > 0) {
                if (distance >= location.w) {
                    return;
                }
                const auto radius = distance / location.w;
                const auto square = radius * radius;
                const auto edge   = 1 - square * square;
                energy *= edge * edge;
            }
            if (cone.w > 0) {
                const auto angle = glm::dot(-direction, glm::vec3{cone});
                if (!(angle >= cone.w)) {
                    return;
                }
                if (tint.w > cone.w) {
                    energy *= glm::smoothstep(cone.w, tint.w, angle);
                }
            }
            const auto decay   = std::max(0.0f, lights.light_decay_[slot / 4][slot % 4]);
            const auto falloff = decay == 2 ? distance * distance : std::pow(distance, decay);
            energy /= std::max(0.01f, falloff);
        }
    }
    float      scatteringPdf{};
    const auto response =
        surface.toon_ && index < punctual
            ? EvaluateToonLight(surface, direction)
            : EvaluateMixture(surface, scratch.lobes_, view, direction, scatteringPdf);
    const auto mis =
        solidAnglePdf > 0 && canBounce ? MisWeight(solidAnglePdf / count, scatteringPdf) : 1.0f;
    const auto crosses = surface.transmission_ > 0 && !surface.thin_walled_ &&
                         glm::dot(surface.geometric_, direction) < 0;
    const auto absorption =
        crosses ? (surface.front_ ? surface.absorption_ : glm::vec3{0}) : path.absorption_;
    path.direct_ = path.throughput_ * response * energy * TraceTransmittance(absorption, distance) *
                   (mis * count);
    if (glm::any(glm::notEqual(path.direct_, glm::vec3{0}))) {
        path.shadow_ = SpawnRay(surface, direction, distance);
    }
}

/**
 * @brief Advance beyond a rejected crossing even when the thread flushes subnormals to zero.
 * @param ray Query whose far endpoint must remain fixed.
 * @param distance Rejected hit along the original ray.
 */
void AdvanceTraceMinimum(TraceRay& ray, float distance) noexcept {
    const auto next =
        std::nextafter(std::max(ray.origin_.w, distance), std::numeric_limits<float>::infinity());
    ray.origin_.w = std::max(next, std::numeric_limits<float>::min());
}

/**
 * @brief Advance the query interval through rejected coverage, or return an accepted crossing.
 * @param scene Prepared scene geometry.
 * @param path PRNG state for independent coverage sampling per candidate.
 * @param ray Current query interval, whose minimum advances on rejection.
 * @param hit Closest crossing from the selected backend.
 * @param shadow Whether a visibility ray is traversing the scene.
 * @return True when the crossing is retained.
 */
bool AcceptTraceHit(
    const TraceScene& scene,
    TracePath&        path,
    TraceRay&         ray,
    const TraceHit&   hit,
    bool              shadow) noexcept {
    const auto& mat = scene.draws_[scene.faces_[hit.triangle_].draw_].Material();
    /*
     * Only rejected surface samples on the transport ray advance its
     * transparency count. Shadow queries must leave the pending path intact.
     */
    bool       eligible = false;
    const auto coverage = (shadow || path.bounces_) && mat.Shadow()
                              ? 0.0f
                              : TraceCoverage(scene, ray, hit, &eligible);
    if (coverage == 1 || (coverage > 0 && Random(path.random_) < coverage)) {
        return true;
    }
    if (!shadow && eligible) {
        ++path.light_path_.transparent_;
    }

    /*
     * Increase only the minimum distance. Rejected cutouts retain the endpoint.
     */
    AdvanceTraceMinimum(ray, hit.distance_);
    return false;
}

/**
 * @brief Add visible sky or indirect environment radiance after a miss.
 * @param scene Captured sky and IBL.
 * @param environment Environment importance distribution.
 * @param path Transport state receiving its last contribution.
 */
void ResolveMiss(
    const TraceScene&       scene,
    const TraceEnvironment& environment,
    TracePath&              path) noexcept {
    const auto direction = glm::vec3{path.ray_.direction_};
    if (!path.bounces_) {
        if (scene.sky_) {
            path.radiance_ += SampleEnvironmentAtlas(
                                  *scene.sky_, direction, scene.sky_rotation_, scene.sky_level_) *
                              scene.sky_intensity_;
            path.coverage_ = 1;
        } else {
            const auto c = scene.background_;
            path.radiance_ += glm::vec3{c.r_, c.g_, c.b_} * c.a_;
            path.coverage_ = c.a_;
        }
    } else if (environment.Available()) {
        const auto mis =
            path.scattering_pdf_ > 0 && path.previous_environment_nee_
                ? MisWeight(
                      path.scattering_pdf_, environment.Pdf(direction) / path.previous_light_count_)
                : 1.0f;
        path.radiance_ += path.throughput_ *
                          TraceTransmittance(path.absorption_, path.ray_.direction_.w) *
                          IncidentRadiance(scene, direction) * (scene.environment_intensity_ * mis);
    }
    path.active_ = false;
}

/**
 * @brief Evaluate a retained hit, prepare its direct visibility ray and sample its next bounce.
 * @param scene Prepared geometry and light inputs.
 * @param environment Importance distribution for environment lighting.
 * @param emitters Emissive mesh importance distribution.
 * @param hit Accepted triangle intersection.
 * @param maxBounces Maximum number of secondary ray launches.
 * @param path Mutable transport state.
 * @param scratch Per-worker temporary leaf samples.
 * @throws std::bad_alloc On growth of the worker storage.
 */
void AdvancePath(
    const TraceScene&       scene,
    const TraceEnvironment& environment,
    const TraceEmitters&    emitters,
    const TraceHit&         hit,
    unsigned                maxBounces,
    TracePath&              path,
    TraceClosureScratch&    scratch) {
    /*
     * Advance from the physical ray origin, including the near clip interval.
     */
    path.light_path_.footprint_ += path.light_path_.spread_ * hit.distance_;
    auto surface = EvaluateTraceSurface(scene, path.ray_, hit, path.light_path_, scratch);
    if (surface.shadow_catcher_) {
        // A shadow receiver is a camera matte. Let a clear ray continue behind its plane.
        auto probe          = surface;
        probe.color_        = glm::vec3{1};
        probe.diffuse_only_ = true;
        SampleDirect(
            scene,
            environment,
            emitters,
            probe,
            -glm::vec3{path.ray_.direction_},
            false,
            path,
            scratch);
        AdvanceTraceMinimum(path.ray_, hit.distance_);
        path.active_         = path.ray_.origin_.w < path.ray_.direction_.w;
        path.shadow_catcher_ = glm::any(glm::notEqual(path.direct_, glm::vec3{0}));
        if (path.shadow_catcher_) {
            path.direct_ = surface.color_;
            path.albedo_ = glm::clamp(surface.color_, 0.0f, 1.0f);
            path.normal_ = surface.normal_;
        }
        return;
    }
    path.coverage_ = 1;
    if (path.bounces_ == 0) {
        path.albedo_ = glm::clamp(surface.color_, 0.0f, 1.0f);
        path.normal_ = surface.normal_;
    }
    path.active_ = false;
    path.throughput_ *= TraceTransmittance(path.absorption_, hit.distance_);
    float emissionWeight = 1;
    if (emitters.Available() && path.scattering_pdf_ > 0 && path.previous_light_count_ &&
        glm::dot(surface.emission_, surface.emission_) > 0) {
        const auto lightPdf =
            emitters.Pdf(
                scene, hit, glm::vec3{path.ray_.origin_}, glm::vec3{path.ray_.direction_}) /
            path.previous_light_count_;
        emissionWeight = MisWeight(path.scattering_pdf_, lightPdf);
    }
    path.radiance_ += path.throughput_ * surface.emission_ * emissionWeight;
    if (surface.unlit_) {
        return;
    }
    /*
     * Diffuse irradiation and path regularization use each lobe's own
     * frame and optical state. No averaged roughness enters a BSDF.
     */
    const auto prepare = [&](TraceSurface& leaf, float weight) {
        if (!leaf.diffuse_only_ && !IsToon(leaf.microfacet_) &&
            path.minimum_pdf_ < scene.filter_glossy_) {
            const auto floor =
                std::sqrt(0.5f * std::sqrt(1 - path.minimum_pdf_ / scene.filter_glossy_));
            leaf.roughness_      = std::max(leaf.roughness_, floor);
            leaf.coat_roughness_ = std::max(leaf.coat_roughness_, floor);
        }
        const auto reflected = 1 - leaf.transmission_;
        const auto axis =
            leaf.microfacet_ == MicrofacetModel::TRANSLUCENT ? -leaf.normal_ : leaf.normal_;
        const auto irradiance = AmbientIrradiance(scene.lighting_, axis) *
                                (leaf.ambient_occlusion_ * reflected * (1 - leaf.metalness_) /
                                 std::numbers::pi_v<float>);
        path.radiance_ += path.throughput_ * (leaf.color_ * irradiance + leaf.baked_) * weight;
    };
    if (scratch.lobes_.empty()) {
        prepare(surface, 1.f);
    } else {
        for (auto& lobe : scratch.lobes_) {
            prepare(lobe.surface_, lobe.weight_);
        }
    }
    const auto view = -glm::vec3{path.ray_.direction_};
    SampleDirect(
        scene, environment, emitters, surface, view, path.bounces_ < maxBounces, path, scratch);
    if (path.bounces_ >= maxBounces) {
        return;
    }

    /*
     * A mixture consumes the same three variates as a single reflection.
     * Reuse the residual of the selected interval as its local lobe choice.
     * A delta event cannot be combined with solid-angle densities.
     */
    glm::vec3 random{};
    float     deltaGain = 1.f;
    if (!scratch.lobes_.empty()) {
        random = ScatterVariates(path);
        for (const auto& proposal : scratch.lobes_) {
            if (random.x < proposal.probability_ || &proposal == &scratch.lobes_.back()) {
                random.x  = std::min(random.x / proposal.probability_, 0x1.fffffep-1f);
                surface   = proposal.surface_;
                deltaGain = proposal.weight_ / proposal.probability_;
                break;
            }
            random.x -= proposal.probability_;
        }
    }
    const auto dielectric =
        surface.transmission_ > 0 && Random(path.random_) < surface.transmission_;
    if (scratch.lobes_.empty()) {
        random = ScatterVariates(path);
    }
    const auto sample   = dielectric ? SampleTraceDielectric(surface, view, random)
                                     : SampleTraceReflection(surface, view, random);
    const auto outgoing = sample.direction_;
    if (!(glm::dot(outgoing, outgoing) > 0)) {
        return;
    }
    path.scattering_pdf_ = 0;
    if (sample.delta_) {
        path.throughput_ *= sample.weight_ * deltaGain;
    } else {
        float      pdf{};
        const auto response = EvaluateMixture(surface, scratch.lobes_, view, outgoing, pdf);
        if (!(pdf > 0)) {
            return;
        }
        path.throughput_ *= response / pdf;
        path.scattering_pdf_ = pdf;
        path.minimum_pdf_    = std::min(path.minimum_pdf_, pdf);
    }
    if (dielectric && !surface.thin_walled_ && glm::dot(surface.geometric_, outgoing) < 0) {
        path.absorption_ = surface.front_ ? surface.absorption_ : glm::vec3{0};
    }
    const auto peak = std::max({path.throughput_.x, path.throughput_.y, path.throughput_.z});
    if (!(peak > 0 && std::isfinite(peak))) {
        return;
    }
    /*
     * Delay roulette until the initial bounces have finished. The square root retains
     * more low-energy paths and unit-throughput reflections always survive.
     */
    if (path.bounces_ >= 3) {
        const auto survive = std::sqrt(std::min(peak, 1.f));
        if (Random(path.random_) >= survive) {
            return;
        }
        path.throughput_ /= survive;
    }
    path.ray_ = SpawnRay(surface, glm::normalize(outgoing), std::numeric_limits<float>::infinity());
    /*
     * Thin translucent events increment transmission depth without
     * entering an absorbing volume. Light Path also sees the diffuse flag.
     */
    const bool transmitted = surface.microfacet_ == MicrofacetModel::TRANSLUCENT ||
                             (dielectric && glm::dot(surface.geometric_, outgoing) < 0);
    path.light_path_.Scatter(sample.diffuse_, sample.delta_, transmitted);
    ++path.bounces_;
    path.active_ = true;
}

/**
 * @brief Batch closest-hit queries and repeat only rays whose candidates fail surface visibility.
 * @param scene Prepared geometry.
 * @param query Intersection backend.
 * @param paths Path states of the current tile.
 * @param candidates Indices of paths with pending queries, compacted in place.
 * @param rays Reusable query buffer.
 * @param hits Reusable result buffer.
 * @param rejected Reusable flags for candidate compaction.
 * @param prefetched First answers, when submitted together with another ray list.
 * @param shadow Select direct visibility rays instead of transport rays.
 * @param worker Tile storage for serial queries, replaced by range-local storage in parallel.
 * @param parallelShading Whether this batch can use the shared host scheduler.
 * @param stop Cancellation token.
 * @param resolve Callback for each accepted crossing or miss.
 */
template <class Resolve>
void ResolveQueries(
    const TraceScene&          scene,
    const TraceQueries&        query,
    std::span<TracePath>       paths,
    std::vector<unsigned>&     candidates,
    std::vector<TraceRay>&     rays,
    std::vector<TraceHit>&     hits,
    std::vector<std::uint8_t>& rejected,
    std::span<const TraceHit>  prefetched,
    bool                       shadow,
    TraceClosureScratch&       worker,
    bool                       parallelShading,
    TraceStopToken             stop,
    Resolve                    resolve) {
    while (!candidates.empty() && !stop.stop_requested()) {
        if (prefetched.empty()) {
            rays.clear();
            for (const auto index : candidates) {
                rays.push_back(shadow ? paths[index].shadow_ : paths[index].ray_);
            }
            hits.resize(rays.size());
            query(rays, hits);
            if (stop.stop_requested()) {
                return;
            }
            prefetched = hits;
        }
        rejected.resize(candidates.size());
        const bool parallel = kParallelWorkEnabled && parallelShading && candidates.size() >= 1024;
        const auto shade    = [&](std::size_t first, std::size_t last) {
            TraceClosureScratch local;
            auto&               scratch = parallel ? local : worker;
            for (auto offset = first; offset < last; ++offset) {
                auto&       path = paths[candidates[offset]];
                auto&       ray  = shadow ? path.shadow_ : path.ray_;
                const auto& hit  = prefetched[offset];
                rejected[offset] = 0;
                if (hit.triangle_ == TraceHit::miss_ ||
                    (shadow && hit.triangle_ == path.light_triangle_) ||
                    AcceptTraceHit(scene, path, ray, hit, shadow)) {
                    resolve(path, hit, scratch);
                } else if (ray.origin_.w < ray.direction_.w) {
                    rejected[offset] = 1;
                } else {
                    resolve(path, TraceHit{ray.direction_.w}, scratch);
                }
            }
        };
        if (parallel) {
            // Device batches share one queue. Shade their independent hits on the host pool.
            ParallelForRanges(std::size_t{}, candidates.size(), 256, shade);
        } else {
            shade(0, candidates.size());
        }
        std::size_t remaining = 0;
        for (std::size_t offset = 0; offset < candidates.size(); ++offset) {
            if (rejected[offset]) {
                candidates[remaining++] = candidates[offset];
            }
        }
        candidates.resize(remaining);
        prefetched = {};
    }
}

}  // namespace

/**
 * @brief Keep wavefront buffers resident for successive tiles on the same worker.
 */
class TraceTileScratch final {
public:

    /**
     * @brief One shared allocation per worker for sequential hit evaluation.
     */
    TraceClosureScratch closures_;

    /**
     * @brief Path states and compacted query index lists, reused as sample advance changes.
     */
    std::vector<TracePath>    paths_;
    std::vector<unsigned>     active_, wave_, shadow_;
    std::vector<std::uint8_t> rejected_;
    std::vector<std::size_t>  pixels_;

    /**
     * @brief Per-pixel filter keys followed by optional aperture keys.
     */
    std::vector<glm::uvec2> sequences_;

    /**
     * @brief Packed query inputs and outputs passed to the selected device.
     */
    std::vector<TraceRay> rays_;
    std::vector<TraceHit> hits_, combined_hits_;
};

namespace {

/**
 * @brief Integrate a contiguous tile using bounded buffers reused across all samples.
 * @param scene Prepared scene.
 * @param environment IBL importance sampler.
 * @param emitters Emissive mesh importance distribution.
 * @param options Sampling controls.
 * @param query Batch intersector.
 * @param first First pixel in row-major order.
 * @param tile Actual tile width and height after edge cropping.
 * @param pixels Accumulated frame, with writes confined to this tile.
 * @param guides Optional entire guide images. This tile writes only its own ranges.
 * @param batchMaximum Largest number of pending paths allowed in a single device batch.
 * @param parallelShading True when the tile submits GPU queries from a single worker.
 * @param firstSample First sample index in the pass.
 * @param sampleEnd One past the last sample index.
 * @param scratch Temporary buffers reused by the current worker.
 * @param stop Cancellation token.
 */
void IntegrateTile(
    const TraceScene&       scene,
    const TraceEnvironment& environment,
    const TraceEmitters&    emitters,
    const TraceOptions&     options,
    const TraceQueries&     query,
    std::size_t             first,
    PixelSize               tile,
    std::span<Color>        pixels,
    TraceGuides*            guides,
    std::size_t             batchMaximum,
    bool                    parallelShading,
    unsigned                firstSample,
    unsigned                sampleEnd,
    TraceTileScratch&       scratch,
    TraceStopToken          stop) {
    const auto tilePixels = static_cast<std::size_t>(tile.width_) * tile.height_;
    const auto layers     = std::min<unsigned>(
        sampleEnd - firstSample, static_cast<unsigned>(batchMaximum / tilePixels));
    const auto capacity  = tilePixels * layers;
    auto&      locations = scratch.pixels_;
    locations.resize(tilePixels);
    for (int row = 0; row < tile.height_; ++row) {
        const auto offset = first + static_cast<std::size_t>(row) * options.size_.width_;
        const auto begin  = locations.begin() + static_cast<std::size_t>(row) * tile.width_;
        std::iota(begin, begin + tile.width_, offset);
    }
    /*
     * Shuffle once per pixel and pass. Compact dispatches still use the original
     * film coordinates, so a change of preview interval cannot restart a sequence.
     */
    auto&      sequences  = scratch.sequences_;
    const bool procedural = scene.film_.Procedural();
    const bool hasPupil   = !procedural && scene.lens_.x > 0;
    const bool needFilter = procedural || sampleEnd > 1;
    if (needFilter || hasPupil) {
        sequences.resize(tilePixels * (hasPupil ? 2 : 1));
        for (std::size_t i = 0; i < tilePixels; ++i) {
            if (procedural) {
                const auto pixelSeed =
                    options.seed_ ^ (static_cast<unsigned>(locations[i]) * 0x9e3779b9u);
                sequences[i] = {Permute(pixelSeed ^ 0x68bc21ebu), Permute(pixelSeed ^ 0xc2b2ae35u)};
                continue;
            }
            const auto x = static_cast<unsigned>(locations[i] % options.size_.width_);
            const auto y = options.size_.height_ - 1u -
                           static_cast<unsigned>(locations[i] / options.size_.width_);
            sequences[i] = scene.film_.Sequence(x, y, options.seed_, 0);
            if (hasPupil) {
                sequences[tilePixels + i] = scene.film_.Sequence(x, y, options.seed_, 1);
            }
        }
    }
    auto& paths    = scratch.paths_;
    auto& active   = scratch.active_;
    auto& wave     = scratch.wave_;
    auto& shadow   = scratch.shadow_;
    auto& rejected = scratch.rejected_;
    auto& rays     = scratch.rays_;
    auto& hits     = scratch.hits_;
    paths.resize(capacity);
    active.reserve(capacity);
    wave.reserve(capacity);
    rejected.reserve(capacity);
    shadow.reserve(capacity);
    rays.reserve(capacity);
    hits.reserve(capacity);
    for (unsigned sample = firstSample; sample < sampleEnd && !stop.stop_requested();) {
        // Combine sample layers on small images while bounding the dispatch and cancellation
        // latency.
        const auto batch         = std::min(layers, sampleEnd - sample);
        const auto count         = tilePixels * batch;
        const auto parallelBatch = kParallelWorkEnabled && parallelShading && count >= 4096;
        active.resize(count);
        const auto seedPaths = [&](std::size_t begin, std::size_t end) {
            auto layer = static_cast<unsigned>(begin / tilePixels);
            auto local = begin % tilePixels;
            while (begin < end) {
                const auto seed   = (sample + layer) * 0x85ebca6bu;
                const auto finish = begin + std::min(end - begin, tilePixels - local);
                for (; begin < finish; ++begin, ++local) {
                    auto&      path      = paths[begin];
                    const auto pixel     = static_cast<unsigned>(locations[local]);
                    path                 = {};
                    const auto pixelSeed = options.seed_ ^ (pixel * 0x9e3779b9u);
                    path.sample_         = sample + layer;
                    path.pixel_seed_     = pixelSeed;
                    path.random_         = seed ^ pixelSeed;
                    path.ray_            = CameraRay(
                        scene,
                        options.size_,
                        pixel,
                        path.sample_,
                        needFilter ? sequences[local] : glm::uvec2{0},
                        hasPupil ? sequences[tilePixels + local] : glm::uvec2{0},
                        path.light_path_);
                    active[begin] = static_cast<unsigned>(begin);
                }
                local = 0;
                ++layer;
            }
        };
        if (parallelBatch) {
            ParallelForRanges(std::size_t{}, count, 1024, seedPaths);
        } else {
            seedPaths(0, count);
        }
        std::span<const TraceHit> nextHits;
        while (!active.empty() && !stop.stop_requested()) {
            wave.assign(active.begin(), active.end());
            shadow.clear();
            ResolveQueries(
                scene,
                query,
                paths,
                active,
                rays,
                hits,
                rejected,
                nextHits,
                false,
                scratch.closures_,
                parallelShading,
                stop,
                [&](TracePath& path, const TraceHit& hit, TraceClosureScratch& closures) {
                    if (hit.triangle_ == TraceHit::miss_) {
                        ResolveMiss(scene, environment, path);
                    } else {
                        AdvancePath(
                            scene,
                            environment,
                            emitters,
                            hit,
                            options.max_bounces_,
                            path,
                            closures);
                    }
                });
            if (stop.stop_requested()) {
                break;
            }
            nextHits      = {};
            bool hasMatte = false;
            for (const auto index : wave) {
                const auto& path = paths[index];
                hasMatte |= path.shadow_catcher_;
                if (path.shadow_catcher_ || glm::any(glm::notEqual(path.direct_, glm::vec3{0}))) {
                    shadow.push_back(index);
                }
                if (path.active_) {
                    active.push_back(index);
                }
            }
            std::span<const TraceHit> shadowHits;
            const auto                combinedSize = shadow.size() + active.size();
            if (parallelShading && !hasMatte && !shadow.empty() && !active.empty() &&
                combinedSize <= batchMaximum) {
                // Nearest-hit queries are independent. Resolve shadow visibility first so
                // transparent coverage consumes random values in the original path order.
                rays.clear();
                for (const auto index : shadow) {
                    rays.push_back(paths[index].shadow_);
                }
                for (const auto index : active) {
                    rays.push_back(paths[index].ray_);
                }
                auto& combined = scratch.combined_hits_;
                combined.resize(combinedSize);
                query(rays, combined);
                const std::span<const TraceHit> results = combined;
                shadowHits                              = results.first(shadow.size());
                nextHits                                = results.subspan(shadow.size());
            }
            ResolveQueries(
                scene,
                query,
                paths,
                shadow,
                rays,
                hits,
                rejected,
                shadowHits,
                true,
                scratch.closures_,
                parallelShading,
                stop,
                [](TracePath& path, const TraceHit& hit, TraceClosureScratch&) {
                    const auto clear =
                        hit.triangle_ == TraceHit::miss_ || hit.triangle_ == path.light_triangle_;
                    if (path.shadow_catcher_) {
                        if (!clear) {
                            path.radiance_ += path.direct_;
                            path.coverage_ = 1;
                            path.active_   = false;
                        }
                        path.shadow_catcher_ = false;
                    } else if (clear) {
                        path.radiance_ += path.direct_;
                    }
                    path.direct_ = {};
                });
            if (hasMatte) {
                std::erase_if(active, [&](unsigned index) { return !paths[index].active_; });
            }
        }
        if (stop.stop_requested()) {
            return;
        }
        const auto guideWeight = 1.0f / static_cast<float>(options.samples_per_pixel_);
        const auto accumulate  = [&](std::size_t begin, std::size_t end) {
            // Each range owns its pixels, retaining ascending sample order in every pixel.
            for (unsigned layer = 0; layer < batch; ++layer) {
                const auto* layerPaths = paths.data() + layer * tilePixels;
                for (auto local = begin; local < end; ++local) {
                    const auto  offset = locations[local];
                    auto&       pixel  = pixels[offset];
                    const auto& path   = layerPaths[local];
                    pixel.r_ += path.radiance_.r;
                    pixel.g_ += path.radiance_.g;
                    pixel.b_ += path.radiance_.b;
                    pixel.a_ += path.coverage_;
                    if (guides) {
                        auto& albedo = guides->albedo_[offset];
                        auto& normal = guides->normal_[offset];
                        albedo.r_ += path.albedo_.r * guideWeight;
                        albedo.g_ += path.albedo_.g * guideWeight;
                        albedo.b_ += path.albedo_.b * guideWeight;
                        normal.r_ += path.normal_.x * guideWeight;
                        normal.g_ += path.normal_.y * guideWeight;
                        normal.b_ += path.normal_.z * guideWeight;
                    }
                }
            }
        };
        if (parallelBatch && tilePixels >= 2048) {
            ParallelForRanges(std::size_t{}, tilePixels, 512, accumulate);
        } else {
            accumulate(0, tilePixels);
        }
        sample += batch;
    }
}

}  // namespace

/**
 * @brief Create the accumulation buffers and prepare environment importance sampling.
 * @param scene Prepared world-space scene retained by the caller.
 * @param options Sampling and scheduling controls.
 * @param query Owned intersection backend.
 * @param cpu Whether CPU workers may share the backend.
 * @param denoise Whether OIDN guide data is required.
 * @param stop Current render cancellation token.
 * @param tileRenderer Optional device kernel that integrates complete paths.
 * @param indexedPixels Whether the device can combine disjoint tiles in one submission.
 */
TraceIntegrator::TraceIntegrator(
    const TraceScene&   scene,
    const TraceOptions& options,
    TraceQueries&&      query,
    bool                cpu,
    bool                denoise,
    TraceStopToken      stop,
    TraceTileRenderer   tileRenderer,
    bool                indexedPixels)
    : scene_(scene),
      options_(options),
      query_(std::move(query)),
      tile_renderer_(std::move(tileRenderer)),
      gpu_work_(options),
      environment_(tile_renderer_ ? TraceEnvironment{} : TraceEnvironment{scene, stop}),
      emitters_(tile_renderer_ ? TraceEmitters{} : TraceEmitters{scene, stop}),
      cpu_(cpu),
      denoise_(denoise),
      indexed_pixels_(indexedPixels) {
    if (stop.stop_requested()) {
        return;
    }
    const auto count = static_cast<std::size_t>(options.size_.width_) * options.size_.height_;
    pixels_.assign(count, Color{0, 0, 0, 0});
    if (options.noise_threshold_ > 0) {
        adaptive_ = std::make_unique<TraceAdaptiveSampling>(options);
    }
    if (denoise_) {
        guides_.albedo_.assign(count, Color{0, 0, 0, 0});
        guides_.normal_.assign(count, Color{0, 0, 0, 0});
        if (tile_renderer_) {
            gpu_work_.SetGuides(guides_, options.samples_per_pixel_);
        }
    }
}

TraceIntegrator::~TraceIntegrator() = default;

/**
 * @brief Test for early termination without summing the entire frame.
 * @return True for an adaptive image with no active tiles remaining.
 */
bool TraceIntegrator::Converged() const noexcept {
    return adaptive_ && adaptive_->AllConverged();
}

/**
 * @brief Allocate serial path queues on first use and retain their capacity between passes.
 * @return Job-owned scratch for the unshared CPU execution path.
 */
TraceTileScratch& TraceIntegrator::SerialScratch() {
    if (!serial_scratch_) {
        serial_scratch_ = std::make_unique<TraceTileScratch>();
    }
    return *serial_scratch_;
}

/**
 * @brief Bound a sampling pass independently of the preview cadence.
 * @param samples Completed sample index.
 * @return Next convergence check or the configured SPP cap.
 */
unsigned TraceIntegrator::NextCheck(unsigned samples) const noexcept {
    return adaptive_ ? adaptive_->NextCheck(samples) : options_.samples_per_pixel_;
}

/**
 * @brief Submit a dense or indexed output slice, retrying only uncommitted work.
 * @param pixel First linear frame index.
 * @param extent Shape of the output slice.
 * @param first Inclusive start sample.
 * @param end Exclusive end sample.
 * @param stop Cancellation between device submissions.
 * @param indices Frame indices borrowed until the synchronous submission returns.
 * @return False if the caller must retry the same range using a smaller slice.
 */
bool TraceIntegrator::SubmitSlice(
    std::size_t                    pixel,
    PixelSize                      extent,
    unsigned                       first,
    unsigned                       end,
    TraceStopToken                 stop,
    std::span<const std::uint32_t> indices) {
    const auto destination = adaptive_ ? adaptive_->Batch() : std::span{pixels_};
    gpu_work_.SetPixelIndices(indices);
    try {
        tile_renderer_(pixel, extent, first, end, destination, gpu_work_, stop);
    } catch (const TraceException& failure) {
        gpu_work_.SetPixelIndices({});
        const auto count = static_cast<unsigned>(extent.width_) * extent.height_;
        if ((failure.code_ == TraceError::OUT_OF_MEMORY ||
             failure.code_ == TraceError::RESOURCE_LIMIT) &&
            gpu_work_.ReducePixelLimit(count)) {
            return false;
        }
        throw;
    } catch (...) {
        gpu_work_.SetPixelIndices({});
        throw;
    }
    gpu_work_.SetPixelIndices({});
    return true;
}

/**
 * @brief Gather active adaptive tiles without allocating a full frame of pixel indices.
 * @param first Inclusive start sample.
 * @param end Exclusive end sample.
 * @param stop Cancellation between submissions and statistical updates.
 */
void TraceIntegrator::RenderIndexedPass(unsigned first, unsigned end, TraceStopToken stop) {
    const auto& plan  = adaptive_->Plan();
    const auto  width = static_cast<unsigned>(options_.size_.width_);
    const auto  batch = adaptive_->Batch();
    const bool  dense = adaptive_->AllActive(first);
    for (std::size_t origin = 0; dense && origin < batch.size() && !stop.stop_requested();) {
        const auto count =
            std::min<std::size_t>(batch.size() - origin, gpu_work_.Pixels(end - first));
        if (SubmitSlice(origin, {static_cast<int>(count), 1}, first, end, stop)) {
            origin += count;
        }
    }
    std::size_t tile = dense ? plan.Count() : 0;
    unsigned    offset{};
    while (tile < plan.Count() && !stop.stop_requested()) {
        const auto limit = gpu_work_.Pixels(end - first);
        active_pixels_.clear();
        active_pixels_.reserve(std::min<std::size_t>(limit, batch.size()));
        while (tile < plan.Count() && active_pixels_.size() < limit) {
            if ((tile & 4095u) == 0 && stop.stop_requested()) {
                return;
            }
            if (!adaptive_->Converged(tile)) {
                const auto [origin, extent] = plan.At(tile);
                const auto columns          = static_cast<unsigned>(extent.width_);
                const auto count            = columns * extent.height_;
                if (count == 1) {
                    active_pixels_.push_back(static_cast<std::uint32_t>(origin));
                } else {
                    while (offset < count && active_pixels_.size() < limit) {
                        active_pixels_.push_back(
                            static_cast<std::uint32_t>(origin) + (offset / columns) * width +
                            offset % columns);
                        ++offset;
                    }
                    if (offset < count) {
                        break;
                    }
                    offset = 0;
                }
            }
            ++tile;
        }
        std::span<const std::uint32_t> remaining{active_pixels_};
        while (!remaining.empty() && !stop.stop_requested()) {
            const auto count =
                std::min<std::size_t>(remaining.size(), gpu_work_.Pixels(end - first));
            const auto slice = remaining.first(count);
            // Only singleton tiles guarantee that adjacent tile IDs follow pixel order.
            const bool contiguous = options_.tile_size_.width_ == 1 &&
                                    options_.tile_size_.height_ == 1 &&
                                    slice.back() - slice.front() == count - 1;
            if (SubmitSlice(
                    slice.front(),
                    {static_cast<int>(count), 1},
                    first,
                    end,
                    stop,
                    contiguous ? slice.first(0) : slice)) {
                remaining = remaining.subspan(count);
            }
        }
    }
    if (stop.stop_requested() || !adaptive_->CheckDue(end)) {
        return;
    }
    const auto merge = [&](std::size_t begin, std::size_t last) {
        for (auto index = begin; index < last && !stop.stop_requested(); ++index) {
            if (!adaptive_->Converged(index)) {
                adaptive_->Merge(index, end, pixels_);
            }
        }
    };
    if (kParallelWorkEnabled && plan.Count() >= 256) {
        ParallelForRanges(std::size_t{}, plan.Count(), 128, merge);
    } else {
        merge(0, plan.Count());
    }
}

/**
 * @brief Distribute a complete sampling interval across host workers or the device queue.
 * @param first Inclusive sample index.
 * @param end Exclusive sample index.
 * @param stop Cancellation of the current job.
 */
void TraceIntegrator::RenderPass(unsigned first, unsigned end, TraceStopToken stop) {
    if (tile_renderer_) {
        if (adaptive_ && indexed_pixels_) {
            RenderIndexedPass(first, end, stop);
            return;
        }
        TraceTileCursor cursor;
        while (!stop.stop_requested() && !RenderCooperativeTile(cursor, first, end, stop)) {
            // The next slice takes its dimensions from the latest completed submissions.
        }
        return;
    }
    const auto dimensions = options_.size_;
    const auto configured = options_.tile_size_;
    const auto area = static_cast<std::size_t>(std::min(configured.width_, dimensions.width_)) *
                      std::min(configured.height_, dimensions.height_);
    const auto queryLimit = std::min<std::size_t>(options_.gpu_batch_size_, kHostQueryPaths);
    const auto batch      = std::max(area, cpu_ ? kCpuTile : queryLimit);
    const auto plan =
        adaptive_
            ? adaptive_->Plan()
            : TraceTilePlan{dimensions, configured, std::min(batch, cpu_ ? kCpuTile : kGpuTile)};
    const auto tiles = plan.Count();
    const auto merge = adaptive_ && adaptive_->CheckDue(end);
    const auto renderTile =
        [&](std::size_t index, TraceTileScratch& scratch, TraceStopToken token) {
            if (adaptive_ && adaptive_->Converged(index)) {
                return;
            }
            const auto [pixel, extent] = plan.At(index);
            IntegrateTile(
                scene_,
                environment_,
                emitters_,
                options_,
                query_,
                pixel,
                extent,
                adaptive_ ? adaptive_->Batch() : std::span{pixels_},
                denoise_ ? &guides_ : nullptr,
                batch,
                !cpu_,
                first,
                end,
                scratch,
                token);
            if (merge && !token.stop_requested()) {
                adaptive_->Merge(index, end, pixels_);
            }
        };

#if !NXR_RENDER_TRACER_COOPERATIVE
    if (cpu_ && tiles > 1 && (!options_.cpu_threads_ || options_.cpu_threads_ > 1)) {
#if defined(NXR_RENDER_NERION_PARALLEL)
        if (!options_.cpu_threads_) {
            // Work stealing can give one thread several ranges. Reuse its queues for the pass.
            oneapi::tbb::enumerable_thread_specific<TraceTileScratch> workers;
            ParallelForRanges(std::size_t{}, tiles, 4, [&](std::size_t begin, std::size_t finish) {
                auto& scratch = workers.local();
                for (auto index = begin; index < finish && !stop.stop_requested(); ++index) {
                    renderTile(index, scratch, stop);
                }
            });
            return;
        }
#endif
        const auto               requested = options_.cpu_threads_
                                                 ? options_.cpu_threads_
                                                 : std::max(std::thread::hardware_concurrency(), 1u);
        const auto               workers   = std::min(tiles, static_cast<std::size_t>(requested));
        std::atomic<std::size_t> next{};
        std::atomic<bool>        failed{};
        std::mutex               lock;
        std::exception_ptr       failure;
        const auto               render = [&] {
            try {
                TraceTileScratch scratch;
                while (!stop.stop_requested() && !failed.load(std::memory_order_relaxed)) {
                    const auto index = next.fetch_add(1, std::memory_order_relaxed);
                    if (index >= tiles) {
                        return;
                    }
                    renderTile(index, scratch, stop);
                }
            } catch (...) {
                const std::scoped_lock guard{lock};
                if (!failure) {
                    failure = std::current_exception();
                }
                failed.store(true, std::memory_order_relaxed);
            }
        };
        std::vector<std::thread> pool;
        pool.reserve(workers - 1);
        try {
            for (std::size_t worker = 1; worker < workers; ++worker) {
                pool.emplace_back(render);
            }
        } catch (const std::system_error&) {
            // A constrained host can still finish with the workers that already started.
        }
        render();
        for (auto& worker : pool) {
            worker.join();
        }
        if (failure) {
            std::rethrow_exception(failure);
        }
        return;
    }
#endif

    auto& scratch = SerialScratch();
    for (std::size_t index = 0; index < tiles && !stop.stop_requested(); ++index) {
        renderTile(index, scratch, stop);
    }
}

/**
 * @brief Render one bounded tile slice and retain its cursor for the next scheduling step.
 * @param cursor Current logical tile and offset within it.
 * @param first First sample index for this tile.
 * @param end One past the last sample index for this tile.
 * @param stop Current render cancellation token.
 * @return True when all tiles in the pass have finished.
 */
bool TraceIntegrator::RenderCooperativeTile(
    TraceTileCursor& cursor,
    unsigned         first,
    unsigned         end,
    TraceStopToken   stop) {
    constexpr std::size_t kCooperativeTile = 32;
    const auto            hardLimit        = static_cast<std::size_t>(options_.gpu_batch_size_);
    const auto            logicalLimit     = tile_renderer_ ? hardLimit
                                             : cpu_         ? kCooperativeTile
                                                            : std::min(kGpuTile, hardLimit);
    /*
     * Metal queues successive sample batches against one shared output. Keep all
     * available lanes busy and amortize the final host wait over a larger dense
     * slice. Samples() still enforces the measured dispatch budget.
     */
    const auto slices = indexed_pixels_ && !adaptive_ ? 1u : end - first;
    const auto limit  = tile_renderer_ ? std::size_t{gpu_work_.Pixels(slices)} : logicalLimit;
    const auto plan   = adaptive_ ? adaptive_->Plan()
                                  : TraceTilePlan{options_.size_, options_.tile_size_, logicalLimit};
    while (adaptive_ && cursor.tile_ < plan.Count() && !adaptive_->PendingTile(cursor.tile_, end)) {
        ++cursor.tile_;
    }
    if (cursor.tile_ >= plan.Count()) {
        return true;
    }
    if (stop.stop_requested()) {
        return false;
    }
    const auto [origin, firstTile] = plan.At(cursor.tile_);
    if (!cursor.offset_) {
        auto tile          = firstTile;
        auto groupEnd      = cursor.tile_ + 1;
        cursor.group_rows_ = 1;
        if (adaptive_ && tile_renderer_ && !options_.tile_size_.width_) {
            const auto frameWidth     = static_cast<std::size_t>(options_.size_.width_);
            const auto remainingWidth = frameWidth - origin % frameWidth;
            while (groupEnd < plan.Count() &&
                   static_cast<std::size_t>(tile.width_) < remainingWidth &&
                   adaptive_->PendingTile(groupEnd, end)) {
                tile.width_ += plan.At(groupEnd).second.width_;
                ++groupEnd;
            }
            // A completed statistical group records its sample count at merge. Reuse that
            // marker to coalesce partial rows without allocating a second activity mask.
            // At preview boundaries only full rows can advance the cursor unambiguously.
            const auto columns = plan.Columns();
            if (adaptive_->CheckDue(end) || groupEnd - cursor.tile_ == columns) {
                for (auto rowEnd = groupEnd; columns <= plan.Count() - rowEnd;) {
                    rowEnd += columns;
                    const auto rowStart = rowEnd - (groupEnd - cursor.tile_);
                    auto       next     = rowStart;
                    while (next < rowEnd && adaptive_->PendingTile(next, end)) {
                        ++next;
                    }
                    if (next != rowEnd) {
                        break;
                    }
                    tile.height_ += plan.At(rowStart).second.height_;
                    ++cursor.group_rows_;
                }
            }
        }
        cursor.group_extent_ = tile;
        cursor.group_end_    = groupEnd;
    }
    const auto      tile  = cursor.group_extent_;
    const auto      width = static_cast<std::size_t>(tile.width_);
    const auto      x     = cursor.offset_ % width;
    const auto      y     = cursor.offset_ / width;
    const auto      pixel = origin + y * options_.size_.width_ + x;
    const PixelSize extent{
        static_cast<int>(std::min(limit, width - x)),
        x == 0 && width <= limit ? static_cast<int>(std::min(limit / width, tile.height_ - y)) : 1};
    const auto count = static_cast<unsigned>(extent.width_) * extent.height_;
    if (tile_renderer_) {
        if (!SubmitSlice(pixel, extent, first, end, stop)) {
            return false;
        }
    } else {
        const auto destination = adaptive_ ? adaptive_->Batch() : std::span{pixels_};
        IntegrateTile(
            scene_,
            environment_,
            emitters_,
            options_,
            query_,
            pixel,
            extent,
            destination,
            denoise_ ? &guides_ : nullptr,
            cpu_ ? kCpuTile : std::max<std::size_t>(count, std::min(hardLimit, kHostQueryPaths)),
            !cpu_,
            first,
            end,
            SerialScratch(),
            stop);
    }
    if (stop.stop_requested()) {
        return false;
    }
    cursor.offset_ += count;
    if (cursor.offset_ == width * tile.height_) {
        if (adaptive_ && adaptive_->CheckDue(end)) {
            for (std::size_t row = 0; row < cursor.group_rows_; ++row) {
                for (auto index = cursor.tile_; index < cursor.group_end_; ++index) {
                    adaptive_->Merge(index + row * plan.Columns(), end, pixels_);
                }
            }
        }
        if (cursor.group_end_ - cursor.tile_ == plan.Columns()) {
            cursor.tile_ += cursor.group_rows_ * plan.Columns();
        } else {
            cursor.tile_ = cursor.group_end_;
        }
        cursor.offset_ = 0;
    }
    return cursor.tile_ == plan.Count();
}

/**
 * @brief Normalize the accumulated radiance to straight alpha.
 * @param sum Premultiplied channel sums.
 * @param samples Number of contributions per pixel.
 * @return Straight-alpha linear pixel and mean coverage.
 * @throws TraceException If radiance or coverage is not finite.
 */
Color ResolveTracePixel(Color sum, unsigned samples) {
    Color pixel = sum;
    if (sum.a_ >= 1) {
        const auto scale = 1 / sum.a_;
        pixel.r_ *= scale;
        pixel.g_ *= scale;
        pixel.b_ *= scale;
    } else if (sum.a_ > 0) {
        // Divide directly so the reciprocal of subnormal coverage cannot overflow.
        pixel.r_ /= sum.a_;
        pixel.g_ /= sum.a_;
        pixel.b_ /= sum.a_;
    }
    if (!std::isfinite(pixel.r_) || !std::isfinite(pixel.g_) || !std::isfinite(pixel.b_) ||
        !std::isfinite(sum.a_)) {
        throw TraceException{
            TraceError::NUMERICAL_FAILURE, "Non-finite path trace radiance or coverage"};
    }
    if (sum.a_ <= 0) {
        return {0, 0, 0, 0};
    }
    pixel.a_ = std::min(1.0f, sum.a_ / float(samples));
    return pixel;
}

/**
 * @brief Resolve one pixel with the sample count from its tile.
 * @param pixel Pixel offset in row-major order.
 * @param samples Current fixed-mode sample count.
 * @return Straight-alpha linear color and coverage.
 */
Color TraceIntegrator::Resolve(std::size_t pixel, unsigned samples) const {
    auto sum = pixels_[pixel];
    if (adaptive_ && !adaptive_->CheckDue(samples)) {
        const auto partial = adaptive_->Pending(pixel);
        sum.r_ += partial.r_;
        sum.g_ += partial.g_;
        sum.b_ += partial.b_;
        sum.a_ += partial.a_;
    }
    return ResolveTracePixel(sum, adaptive_ ? adaptive_->Samples(pixel, samples) : samples);
}

/**
 * @brief Aggregate actual path counts after a completed pass.
 * @param samples Current fixed-mode sample count.
 * @return Sampling and convergence statistics.
 */
TraceSampling TraceIntegrator::Sampling(unsigned samples) const noexcept {
    if (adaptive_) {
        return adaptive_->Summary(samples);
    }
    return {
        samples, samples, static_cast<double>(samples), std::uint64_t(samples) * pixels_.size()};
}

/**
 * @brief Convert the final image without allocating a second HDR buffer.
 * @param stop Current render cancellation token.
 * @return Owned normalized linear frame.
 */
std::vector<Color> TraceIntegrator::Finish(TraceStopToken stop) {
    const auto resolve = [&](std::size_t begin, std::size_t end) {
        for (auto index = begin; index < end; ++index) {
            if (((index - begin) & 1023u) == 0 && stop.stop_requested()) {
                return;
            }
            pixels_[index] = Resolve(index, options_.samples_per_pixel_);
            if (adaptive_ && denoise_) {
                const auto norm = static_cast<float>(options_.samples_per_pixel_) /
                                  adaptive_->Samples(index, options_.samples_per_pixel_);
                auto& albedo = guides_.albedo_[index];
                auto& normal = guides_.normal_[index];
                albedo.r_ *= norm;
                albedo.g_ *= norm;
                albedo.b_ *= norm;
                normal.r_ *= norm;
                normal.g_ *= norm;
                normal.b_ *= norm;
            }
        }
    };
    if (kParallelWorkEnabled && pixels_.size() >= 65536) {
        ParallelForRanges(std::size_t{0}, pixels_.size(), 4096, resolve);
    } else {
        resolve(0, pixels_.size());
    }
    if (stop.stop_requested()) {
        return {};
    }
    return std::move(pixels_);
}

}  // namespace XOS::Nerion::Detail
