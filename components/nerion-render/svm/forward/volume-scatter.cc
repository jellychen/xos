/**
 * @file volume-scatter.cc
 * @brief Integrate direct scattering on a placement's central view ray before raster submission.
 */

#include "volume-binding.h"
#include "../nodes/volume-phase.h"
#include "../nodes/volume-integral.h"
#include "../../adapter/draw.h"
#include "../../adapter/draw-material-pool.h"
#include "../../adapter/scene-lighting.h"
#include "../../scene/geometry-bounds.h"
#include "../../scene/material/surface.h"

#include <glm/common.hpp>
#include <glm/exponential.hpp>
#include <glm/matrix.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
#include <utility>

namespace XOS::Nerion::Detail {
namespace {

/**
 * @brief Centered local box with ray distances parameterized in world units.
 */
struct VolumeBox {
    /**
     * @brief Half-lengths in local coordinates.
     */
    glm::vec3 half_{};

    /**
     * @brief Map a world-space displacement into centered local coordinates.
     */
    glm::mat3 inverse_{};

    /**
     * @brief Intersect an interior ray with the first outgoing box plane.
     * @param point Center-relative world displacement.
     * @param direction Unit world-space direction.
     * @return Nonnegative distance to the exit.
     */
    [[nodiscard]] float Exit(glm::vec3 point, glm::vec3 direction) const noexcept {
        const auto offset = inverse_ * point;
        const auto delta  = inverse_ * direction;
        float      length = std::numeric_limits<float>::infinity();
        for (int axis = 0; axis < 3; ++axis) {
            if (delta[axis] != 0) {
                const float limit = std::copysign(half_[axis], delta[axis]);
                length            = std::min(length, (limit - offset[axis]) / delta[axis]);
            }
        }
        return std::max(0.f, length);
    }
};

/**
 * @brief Compute local-light intensity including cone, range and projected emitter area.
 * @param lights Frozen lighting uniforms.
 * @param index Packed light index.
 * @param toward Direction from the scatter point to the source.
 * @param distance Distance to the center of the light.
 * @param rectangle Whether this is an area emitter.
 * @return Radiance scale for the center sample.
 */
float SourceScale(
    const SceneLighting& lights,
    int                  index,
    glm::vec3            toward,
    float                distance,
    bool                 rectangle) noexcept {
    const auto position = lights.lights_[index];
    const auto energy   = lights.energy_[index];
    const auto cone     = lights.cones_[index];
    if (rectangle) {
        const glm::vec3 width{position.w, energy.w, cone.w};
        const auto      area = 4.f * glm::dot(toward, glm::cross(width, glm::vec3{cone}));
        return std::max(0.f, area) / std::max(0.01f, distance * distance);
    }
    const float decay = std::max(0.f, lights.light_decay_[index / 4][index % 4]);
    const float power = decay == 2.f ? distance * distance : std::pow(distance, decay);
    float       scale = 1.f / std::max(0.01f, power);
    if (position.w > 0) {
        const auto t    = distance / position.w;
        const auto edge = std::max(0.f, 1.f - t * t * t * t);
        scale *= edge * edge;
    }
    if (cone.w > 0) {
        const float angle = glm::dot(-toward, glm::vec3{cone});
        if (angle < cone.w) {
            return 0.f;
        }
        if (energy.w > cone.w) {
            scale *= glm::smoothstep(cone.w, energy.w, angle);
        }
    }
    return scale;
}

/**
 * @brief Integrate direct light including attenuation on both sides of each scattering event.
 * @param mesh Frozen volume coefficients.
 * @param lights All sources submitted for the view.
 * @param box Bounds in the instance's transformed coordinates.
 * @param center World position of the local box center.
 * @param ray Unit view ray pointing into the medium.
 * @param start Signed distance from the box center to the clipped entry.
 * @param length Visible chord in world units.
 * @param attenuation Transmittance used in the preceding multiplicative pass.
 * @param selfShadow Account for the in-medium path to each light.
 * @return Integrated emission and single-scattered radiance reaching the camera.
 */
glm::vec3 Integrate(
    const MeshStandardParameters& mesh,
    const SceneLighting&          lights,
    const VolumeBox&              box,
    glm::vec3                     center,
    glm::vec3                     ray,
    float                         start,
    float                         length,
    glm::vec3                     attenuation,
    bool                          selfShadow) noexcept {
    const auto sigma = mesh.volume_absorption_ + mesh.volume_scattering_;
    if (length <= 0) {
        return {};
    }
    const auto viewIntegral = VolumeIntegral(sigma, length, attenuation);
    const auto emission     = glm::max(mesh.volume_emission_, glm::vec3{0}) * viewIntegral;
    if (mesh.volume_scattering_ == glm::vec3{}) {
        return emission;
    }
    const int  punctual = static_cast<int>(lights.camera_.w);
    const int  areas    = static_cast<int>(lights.environment_.w);
    const auto ambient  = glm::vec3{lights.ambient_} / std::numbers::pi_v<float>;
    const auto g        = mesh.forward_volume_anisotropy_;
    /*
     * Use the exact integral for collinear suns. For oblique and local lights
     * sample four Gauss-Legendre abscissae across the visible interval.
     */
    constexpr float kPositions[]{0.0694318442f, 0.3300094782f, 0.6699905218f, 0.9305681558f};
    constexpr float kWeights[]{0.1739274226f, 0.3260725774f, 0.3260725774f, 0.1739274226f};
    auto            sum = ambient * viewIntegral;
    for (int i = 0; i < punctual + areas; ++i) {
        const bool area      = i >= punctual;
        const int  slot      = area ? SceneLighting::capacity_ - 1 - (i - punctual) : i;
        const auto source    = lights.lights_[slot];
        const bool sun       = !area && source.w < 0;
        const auto energy    = glm::vec3{lights.energy_[slot]};
        const auto direction = glm::vec3{source};
        if (sun && !selfShadow) {
            sum += energy * VolumePhase(ray, direction, g) * viewIntegral;
            continue;
        }
        if (sun && direction == ray) {
            sum += energy * (length * VolumePhase(ray, ray, g)) * glm::exp(-sigma * length);
            continue;
        }
        if (sun && direction == -ray) {
            const auto  peak    = energy * VolumePhase(ray, -ray, g);
            const float clipped = box.Exit(ray * start, -ray);
            for (int channel = 0; channel < 3; ++channel) {
                const float rate = sigma[channel];
                if (rate > 0) {
                    sum[channel] += peak[channel] * std::exp(-rate * clipped) *
                                    (-0.5f * std::expm1(-2.f * rate * length) / rate);
                }
            }
            continue;
        }
        for (int sample = 0; sample != 4; ++sample) {
            const float offset   = length * kPositions[sample];
            const auto  point    = ray * (start + offset);
            auto        toward   = direction;
            float       weight   = length * kWeights[sample];
            float       distance = std::numeric_limits<float>::infinity();
            if (!sun) {
                const auto delta = direction - (center + point);
                distance         = glm::length(delta);
                if (!(distance > 0)) {
                    continue;
                }
                toward = delta / distance;
                weight *= SourceScale(lights, slot, toward, distance, area);
            }
            const float lightPath = selfShadow ? std::min(distance, box.Exit(point, toward)) : 0.f;
            sum += energy * (weight * VolumePhase(ray, toward, g)) *
                   glm::exp(-sigma * (offset + lightPath));
        }
    }
    return emission + mesh.volume_scattering_ * sum;
}

}

/**
 * @brief Resolve adjacent blend operations after gathering every light in the scene.
 * @param filter Packet multiplying the background by the transmittance.
 * @param source Packet adding the in-scattered radiance while retaining destination alpha.
 * @param pool Stable storage for the two unlit state snapshots.
 * @param lighting Complete list of visible lights and camera properties.
 * @param nearPlane Camera clipping distance.
 * @param selfShadow Attenuate light traveling inside the volume.
 */
void BindForwardScatter(
    Draw&                filter,
    Draw&                source,
    DrawMaterialPool&    pool,
    const SceneLighting& lighting,
    float                nearPlane,
    bool                 selfShadow) {
    const auto&     bounds   = filter.geometry_->LocalBounds();
    const auto&     model    = filter.model_;
    const auto&     material = filter.Material();
    const auto&     mesh     = *material.Standard();
    const glm::mat3 basis{model};
    glm::vec3       attenuation{1}, radiance{};
    auto            side = MaterialSide::FRONT;
    if (bounds && glm::determinant(basis) != 0) {
        const auto unpack = [](Vec3 v) { return glm::vec3{v.x_, v.y_, v.z_}; };
        const auto center = glm::vec3{
            model * glm::vec4{unpack(bounds->center_), 1}
        };
        const auto eye     = glm::vec3{lighting.camera_};
        const auto forward = -glm::vec3{glm::transpose(lighting.world_to_view_)[2]};
        const auto ray =
            lighting.eye_direction_.w > 0 || center == eye ? forward : glm::normalize(center - eye);
        const VolumeBox box{
            0.5f * (unpack(bounds->maximum_) - unpack(bounds->minimum_)), glm::inverse(basis)};
        const float half   = box.Exit({}, ray);
        const float cosine = glm::dot(ray, forward);
        if (cosine > 0 && std::isfinite(half)) {
            const float entry  = (nearPlane - glm::dot(center - eye, forward)) / cosine;
            const float start  = std::max(-half, entry);
            const float length = std::max(0.f, half - start);
            side               = entry > -half ? MaterialSide::BACK : MaterialSide::FRONT;
            attenuation = glm::exp(-(mesh.volume_absorption_ + mesh.volume_scattering_) * length);
            radiance =
                Integrate(mesh, lighting, box, center, ray, start, length, attenuation, selfShadow);
        }
    }
    const auto bind = [&](glm::vec3 color, bool add) {
        return pool.Store(material, [&](MeshMaterial& recorded) {
            auto basic     = static_cast<const MeshBasicMaterial&>(recorded).CopyRenderState();
            basic.color_   = {color.r, color.g, color.b, 1.f};
            recorded       = MeshMaterial{std::move(basic)};
            recorded.side_ = side;
            recorded.depth_write_override_ = false;
            recorded.blending_ = add ? MaterialBlendMode::CUSTOM : MaterialBlendMode::MULTIPLY;
            if (add) {
                auto& blend              = recorded.custom_blend_;
                blend.source_rgb_        = MaterialBlendFactor::ONE;
                blend.destination_rgb_   = MaterialBlendFactor::ONE;
                blend.source_alpha_      = MaterialBlendFactor::ZERO;
                blend.destination_alpha_ = MaterialBlendFactor::ONE;
            }
        });
    };
    source.material_ = bind(radiance, true);
    filter.material_ = bind(attenuation, false);
}

}
