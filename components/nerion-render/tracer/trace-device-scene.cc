/**
 * @file trace-device-scene.cc
 * @brief Translate fixed Nerion material parameters into GPU path records.
 */

#include "trace-device-scene.h"
#include "trace-environment.h"
#include "trace-storage-layout.h"
#include "sheen-data.h"
#include "trace-device-attributes.h"
#include "../svm/closure-set.h"
#include "../svm/conductor.h"
#include "../svm/ray-portal.h"
#include "../svm/geometry-fields.h"
#include "../svm/nodes/volume-distribution.h"

#include <glm/common.hpp>
#include <glm/vector_relational.hpp>

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>
#include <map>
#include <stdexcept>
#include <unordered_map>

namespace XOS::Nerion::Detail {
namespace {

/**
 * @brief Convert Nerion's linear RGB structure to a shader-compatible vector.
 * @param color Authored color.
 * @return Linear channels without alpha.
 */
glm::vec3 Rgb(Color color) noexcept {
    return {color.r_, color.g_, color.b_};
}

/**
 * @brief Pack one fixed material when all its active lobes are supported.
 * @param draw Captured material and per-instance tint.
 * @param unsupported First active feature missing from the device material layout.
 * @return Material records matching the device PathMaterial structure.
 */
std::optional<std::array<glm::vec4, 5>> PackDeviceTraceMaterial(
    const Draw&       draw,
    std::string_view& unsupported) {
    const auto& material = draw.Material();
    if (material.AlphaMap()) {
        unsupported = "GPU tracing cannot sample a separate alpha map";
        return {};
    }
    const auto* surface = material.Surface();
    if (surface && surface->bump_map_ && !surface->normal_map_) {
        unsupported = "GPU tracing needs a gradient texture for bump mapping";
        return {};
    }
    const auto cutoff = surface ? surface->alpha_test_ : material.UnlitAlphaThreshold();
    const auto blend = material.Transparent() || material.alpha_hash_ || (!surface && cutoff == -2);
    const auto threshold = surface ? cutoff : (cutoff > 0 ? material.unlit_.alpha_cutoff_ : 0);
    const auto coverage  = material.Opacity() * material.color_.a_;
    auto       tint      = glm::vec4{Rgb(draw.MaterialColor()), 1};
    glm::vec4  specular{};
    glm::vec4  optical{0, 1.5f, 0, 0};
    glm::vec4  absorption{};
    unsigned   kind{};
    bool       flat{};
    if (const auto* standard = material.Standard()) {
        /*
         * Opaque surfaces have no interior medium. Their unused absorption lanes carry
         * clearcoat strength and roughness without changing the five-vector device stride.
         * A separate coating normal, textured lobes or a participating medium require more
         * data. Reject them explicitly until the device can represent both layers.
         */
        if (standard->clearcoat_ > 0) {
            if (standard->transmission_ > 0 || standard->normal_map_ || standard->clearcoat_map_ ||
                standard->clearcoat_roughness_map_ || standard->clearcoat_normal_map_) {
                unsupported =
                    "GPU tracing requires uniform clearcoat on an opaque, unperturbed surface";
                return {};
            }
            absorption.x = std::clamp(standard->clearcoat_, 0.0f, 1.0f);
            absorption.y = std::clamp(standard->clearcoat_roughness_, 0.015f, 1.0f);
        }

        /*
         * Opaque materials store diffuse roughness in the free blue absorption lane.
         * A standalone Diffuse leaf multiplies this base by its green texture channel
         * and hit program. Principled keeps that channel for its independent GGX width.
         * Transmission retains all three attenuation coefficients.
         */
        if (standard->transmission_ <= 0) {
            const bool modulated =
                standard->microfacet_ == MicrofacetModel::DIFFUSE ||
                standard->diffuse_roughness_map_ ||
                (standard->view_response_ && standard->view_response_->paired_roughness_);
            absorption.z = modulated ? standard->diffuse_roughness_
                                     : std::clamp(standard->diffuse_roughness_, 0.f, 1.f);
        }
        const auto sheen = Rgb(standard->sheen_color_);
        if (standard->iridescence_ > 0) {
            unsupported = "GPU tracing does not support thin-film interference";
            return {};
        }
        if (glm::any(glm::greaterThan(sheen, glm::vec3{0}))) {
            unsupported = "GPU tracing does not support layered sheen on a standard material";
            return {};
        }
        if (standard->specular_color_map_ || standard->specular_intensity_map_ ||
            standard->ao_map_) {
            unsupported = "GPU tracing does not support separate specular or occlusion maps";
            return {};
        }
        const bool opticalBoundary = IsOpticalBoundary(standard->microfacet_);
        if (standard->transmission_ > 0 &&
            (standard->thickness_map_ || standard->transmission_map_ ||
             standard->dispersion_ > 0)) {
            unsupported = "GPU tracing requires uniform transmission parameters without dispersion";
            return {};
        }
        const auto ior = opticalBoundary ? std::max(standard->ior_, 1.e-5f)
                                         : std::clamp(standard->ior_, 1.0f, 3.0f);
        const auto f0  = (ior - 1) / (ior + 1);
        tint.w         = std::clamp(
            standard->roughness_,
            opticalBoundary || IsToon(standard->microfacet_) || IsSheen(standard->microfacet_)
                        ? 0.f
                        : 0.015f,
            1.0f);
        specular = {
            glm::clamp(
                f0 * f0 * standard->specular_intensity_ * Rgb(standard->specular_color_),
                0.0f,
                1.0f),
            std::clamp(standard->metalness_, 0.0f, 1.0f)};
        /*
         * Resolve the metal fraction at the hit, after maps and SVM gains.
         * Even a metal factor of one can become transmissive at a later hit.
         */
        const auto transmission = std::clamp(standard->transmission_, 0.0f, 1.0f);
        const auto thin         = !(standard->thickness_ > 0);

        /*
         * The signed boundary mode preserves the existing packed material stride.
         * Positive selects a thin sheet, negative colors each glass event and
         * zero uses the standard solid's two-boundary transmission tint.
         */
        optical = {transmission, ior, thin ? 1.f : standard->tint_interface_ ? -1.f : 0.f, 0};
        const auto attenuationDistance = standard->attenuation_distance_;
        if (transmission > 0 && !thin && attenuationDistance > 0 &&
            std::isfinite(attenuationDistance)) {
            absorption = {
                -glm::log(glm::clamp(Rgb(standard->attenuation_color_), 1e-6f, 1.0f)) /
                    attenuationDistance,
                0};
        }

        /*
         * Combine graph absorption with the refractive surface's own attenuation.
         */
        if (!standard->volume_only_ && !thin && transmission > 0) {
            absorption += glm::vec4{standard->volume_absorption_, 0.f};
        }

        if (standard->volume_only_) {
            optical.z = -2.f;
            /*
             * Null boundaries have no surface lobe. Reuse its four slots for
             * scattering and mean cosine, keeping visibility on total extinction.
             */
            const auto& distribution = standard->volume_distribution_;
            tint                     = distribution && distribution->lobes_.size() == 1
                                           ? distribution->lobes_.front().phase_
                                           : glm::vec4{standard->volume_anisotropy_, 0.f, 0.f, 0.f};
            specular                 = {standard->volume_scattering_, standard->volume_anisotropy_};
            absorption = {standard->volume_absorption_ + standard->volume_scattering_, 0.f};
        } else if (const auto& portal = standard->ray_portal_) {
            /*
             * Model 13 has neither a Fresnel layer nor an interior medium.
             * Preserve all signed vector components and use the unused IOR
             * field as a hit-position selector. The record stays five rows.
             */
            specular   = {portal->position_.value_or(glm::vec3{}), 0.f};
            absorption = {portal->direction_, 0.f};
            optical.y  = portal->position_ ? 0.f : 1.f;
        } else if (standard->conductor_) {
            /*
             * Pure conductors have neither a coating nor an interior medium.
             * Unpack n and k before evaluating any layered lighting terms.
             */
            if (standard->microfacet_ != MicrofacetModel::PRINCIPLED || standard->metalness_ != 1 ||
                standard->clearcoat_ > 0 || standard->transmission_ > 0 ||
                standard->diffuse_roughness_ > 0) {
                unsupported = "GPU tracing requires a pure conductor for complex IOR";
                return {};
            }
            specular   = {standard->conductor_->ior_, 1.f};
            absorption = {standard->conductor_->extinction_, 0.f};
        } else if (standard->microfacet_ == MicrofacetModel::PRINCIPLED) {
            specular = {Rgb(standard->specular_color_), specular.w};
        }
        /*
         * Model five transmits a diffuse lobe. It has no medium or GGX
         * flags and shares the five-vector record with Lambert reflection.
         * Six and seven are transmission-only GGX and Beckmann boundaries.
         * They use the existing index and thickness slots without consuming flag bits.
         * Eight and nine carry the two Toon axes. Material slots G and B
         * carry core size and fade width until the hit resolves the cone.
         * Ten is an opaque black leaf with a unit camera matte weight.
         */
        kind = standard->closures_                                             ? 4u
               : standard->ray_portal_                                         ? 13u
               : standard->microfacet_ == MicrofacetModel::MICROFIBER          ? 11u
               : standard->microfacet_ == MicrofacetModel::ASHIKHMIN           ? 12u
               : standard->microfacet_ == MicrofacetModel::HOLDOUT             ? 10u
               : standard->microfacet_ == MicrofacetModel::TOON_DIFFUSE        ? 8u
               : standard->microfacet_ == MicrofacetModel::TOON_GLOSSY         ? 9u
               : standard->microfacet_ == MicrofacetModel::REFRACTION_GGX      ? 6u
               : standard->microfacet_ == MicrofacetModel::REFRACTION_BECKMANN ? 7u
               : standard->microfacet_ == MicrofacetModel::TRANSLUCENT         ? 5u
               : standard->microfacet_ == MicrofacetModel::DIFFUSE             ? 1u
                                                                               : 2u;
    } else if (const auto* phong = material.Phong()) {
        if (phong->light_map_ || phong->ao_map_) {
            unsupported = "GPU Phong shading cannot read light or occlusion maps";
            return {};
        }
        tint.w =
            std::clamp(std::sqrt(2.0f / (2.0f + std::max(0.0f, phong->shininess_))), 0.015f, 1.0f);
        specular = {Rgb(phong->specular_), 0};
        flat     = phong->flat_shaded_;
        kind     = 2;
    } else if (const auto* diffuse = material.Diffuse()) {
        const auto* toon = material.Toon();
        if (diffuse->light_map_ || diffuse->ao_map_ || (toon && toon->gradient_map_)) {
            unsupported = "GPU diffuse shading cannot read light, occlusion or toon gradient maps";
            return {};
        }
        flat = diffuse->flat_shaded_;
        kind = toon ? 3 : 1;
    } else if (
        material.UsesSurfaceShader() || material.unlit_.light_map_ || material.unlit_.ao_map_ ||
        material.unlit_.environment_.env_map_) {
        unsupported = "GPU tracing cannot represent this custom shader or unlit lighting map";
        return {};
    }
    const auto  side       = material.Transmissive() ? MaterialSide::DOUBLE : material.Side();
    const auto* parameters = material.Standard();
    const bool  angular    = parameters && parameters->view_response_;

    /*
     * Store the IOR level in the upper 16 bits of the exact 24-bit integer range.
     * Dielectric levels occupy 0 through 65534. The last code selects n and k.
     * The absorption record's fourth lane remains reserved for attribute offsets.
     */
    const auto level = parameters && parameters->conductor_ ? 65535u
                       : parameters && parameters->microfacet_ == MicrofacetModel::PRINCIPLED
                           ? static_cast<unsigned>(std::round(
                                 std::clamp(parameters->specular_intensity_, 0.f, 2.f) * 32767.f))
                           : 0u;

    /*
     * The lower five bits are fixed raster, coverage and angular flags.
     * Glass has no Principled level. Its low level bit selects Gaussian slopes
     * in addition to the glass and single-scatter bits. Keep the five-row stride.
     */
    const auto scattering =
        parameters && parameters->microfacet_ == MicrofacetModel::GLASS_BECKMANN ? (15u << 5)
        : parameters && kind == 2u ? (static_cast<unsigned>(parameters->microfacet_) << 5) |
                                         (parameters->multiple_scattering_ ? 0u : 128u)
                                   : 0u;
    const auto flags = (level << 8) | scattering | static_cast<unsigned>(side) | (flat ? 4u : 0u) |
                       (blend ? 8u : 0u) | (angular ? 16u : 0u);
    return std::array{
        tint,
        specular,
        glm::vec4{threshold, coverage, float(flags), float(kind)},
        optical,
        absorption
    };
}

/**
 * @brief Append flat phase lists after every indexed draw and surface closure.
 * @param draws Draw records in the order visible to device traversal.
 * @param records Five vectors per material, with unused surface slots available at null boundaries.
 * @return False if a list address would lose precision in a device float.
 */
bool PackVolumeDistributions(std::span<const Draw> draws, std::vector<glm::vec4>& records) {
    /**
     * @brief First integer beyond which consecutive record indices cannot be represented.
     */
    constexpr std::size_t kLimit = 1u << 24;
    if (draws.size() > kLimit) {
        return false;
    }

    /*
     * Invisible boundaries do not refract. Store the exclusive index bound
     * in their unused IOR so a partial overlap can validate a recovered owner.
     */
    std::unordered_map<const VolumeDistribution*, glm::vec4> ranges;
    for (std::size_t i = 0; i < draws.size(); ++i) {
        const auto* material = draws[i].Material().Standard();
        if (!material || !material->volume_only_) {
            continue;
        }
        /*
         * A null interface has neither a coverage threshold, opacity nor
         * surface tint map. Use those slots for signed RGB volume emission.
         * Write all three even for ordinary absorption and scattering.
         */
        const auto source    = material->volume_emission_;
        records[i * 5 + 2].x = source.x;
        records[i * 5 + 2].y = source.y;
        records[i * 5 + 3].y = float(draws.size());
        records[i * 5 + 3].w = source.z;
        if (!material->volume_distribution_) {
            continue;
        }
        const auto* distribution = material->volume_distribution_.get();
        const auto& lobes        = distribution->lobes_;
        if (lobes.size() < 2) {
            continue;
        }
        auto [entry, inserted] = ranges.try_emplace(distribution);
        if (inserted) {
            const auto first = records.size() / 5;
            if (first >= kLimit || lobes.size() > kLimit - first) {
                return false;
            }
            entry->second = {float(first), -2.f, float(lobes.size()), 0.f};
            for (const auto& lobe : lobes) {
                records.insert(
                    records.end(),
                    {
                        lobe.phase_,
                        glm::vec4{lobe.scattering_, lobe.probability_},
                        glm::vec4{},
                        glm::vec4{0.f, 1.f, -2.f, 0.f},
                        glm::vec4{}
                });
            }
        }
        records[i * 5] = entry->second;
    }
    return true;
}

}  // namespace

/**
 * @brief Convert the shared capture into immutable inputs for the GPU transport kernels.
 * @param scene Prepared scene including material and lighting records.
 * @param stop Cancellation during packing.
 * @param backend Execution backend whose material encoding is required.
 * @param unsupported Diagnostic on the first unsupported scene feature, if any.
 * @param textureLimit Maximum indexed path images, zero for packed storage.
 * @return Shared inputs for compatible device backends.
 */
std::optional<TraceDeviceScene> PackTraceDeviceScene(
    const TraceScene&             scene,
    TraceStopToken                stop,
    [[maybe_unused]] TraceBackend backend,
    std::string_view&             unsupported,
    unsigned                      textureLimit) {
    if (stop.stop_requested()) {
        return {};
    }
    if (!scene.planes_.empty() || scene.local_clipping_) {
        unsupported = "GPU integration does not support scene or local clipping planes";
        return {};
    }
    const auto&      lighting = scene.lighting_;
    TraceDeviceScene packed;
    packed.film_ = scene.film_;
    bool vertexColors{};
    bool extended{};
    /*
     * Only a reachable microfiber leaf needs the shared 16 KiB lookup table.
     */
    bool microfiber{};
    /*
     * Triangle material IDs stay stable. Append the leaf records after all roots
     * using the same immutable material ABI, including their own texture bindings.
     * Ordinary scenes need no extra draw storage.
     */
    std::vector<Draw>     expanded;
    std::span<const Draw> draws = scene.draws_;
    for (const auto& draw : scene.draws_) {
        const auto* standard = draw.Material().Standard();
        if (!standard || !standard->closures_) {
            continue;
        }
        if (expanded.empty()) {
            packed.shader_features_ |= TraceDeviceScene::closures_feature_;
            expanded = scene.draws_;
        }
        for (const auto& leaf : standard->closures_->leaves_) {
            expanded.emplace_back(draw).material_ = DrawMaterial{
                std::shared_ptr<const MeshMaterial>{standard->closures_, &leaf.material_}
            };
        }
    }
    if (!expanded.empty()) {
        draws = expanded;
    }
    /*
     * Pure absorbers also need explicit zero source coefficients in the
     * generic device kernels, even when no HG shader specialization is active.
     */
    bool nullBoundaries = false;
    packed.materials_.reserve(draws.size() * 5);
    for (const auto& draw : draws) {
        if (stop.stop_requested()) {
            return {};
        }
        extended |= NeedsTraceAttributes(draw);
        const auto material = PackDeviceTraceMaterial(draw, unsupported);
        if (!material) {
            return {};
        }
        if (const auto* surface = draw.Material().Standard();
            surface && surface->has_volume_scatter_) {
            packed.shader_features_ |= TraceDeviceScene::volume_scatter_feature_;
        }
        nullBoundaries |= (*material)[3].z == -2.f;
        microfiber |= (*material)[2].w == 11.f;
        if ((*material)[3].x > 0) {
            packed.shader_features_ |= TraceDeviceScene::transmission_feature_;
        }
        vertexColors |= !draw.geometry_->Colors().empty();
        packed.materials_.insert(packed.materials_.end(), material->begin(), material->end());
    }
    packed.view_ = {
        glm::vec4{scene.eye_, scene.near_},
        glm::vec4{scene.forward_, scene.far_},
        glm::vec4{scene.right_, scene.orthographic_ ? 1.f : -scene.lens_.x},
        glm::vec4{scene.up_, scene.sky_level_},
        glm::vec4{scene.bounds_[0], scene.bounds_[1], scene.bounds_[2], scene.bounds_[3]},
        glm::vec4{Rgb(scene.background_), scene.background_.a_},
        lighting.ambient_
    };
    std::ranges::copy(lighting.diffuse_gradient_, packed.view_.begin() + 7);
    // Gradient lighting consumes RGB only. All transport kernels read the filter strength from W.
    packed.view_[7].w = scene.filter_glossy_;
    packed.view_[8].w = 0;
    packed.view_[9].w = 0;
    std::ranges::copy(lighting.diffuse_curvature_, packed.view_.begin() + 10);
    /*
     * Quadratic probe coefficients consume only RGB. Store the X and Z
     * quaternion components here so the view buffer and GGX offsets stay
     * fixed. The atlas metadata holds Y and W alongside gain and encoding.
     */
    packed.view_[10].w = scene.environment_rotation_.x;
    packed.view_[11].w = scene.environment_rotation_.z;
    packed.view_[12].w = scene.sky_rotation_.x;
    packed.view_[13].w = scene.sky_rotation_.z;
    /*
     * A positive right.w selects orthographic projection, zero selects a pinhole and
     * negative values store the pupil radius. The last probe coefficient uses RGB only.
     */
    packed.view_[14].w = scene.lens_.y;

    /*
     * Orthographic projection uses both components of the inverse raster
     * scale. Pinhole cameras need the differential only for wire widths.
     */
    if (scene.orthographic_ || (scene.geometry_fields_ & kWireframeField)) {
        packed.view_[17] = {scene.film_step_, 0, 0};
    }
    /*
     * A material edit can enable a final source-only traversal without
     * changing the program, pipeline or ray acceleration structure.
     */
    packed.view_[17].z = scene.volume_emission_ ? 1.f : 0.f;
    const auto atlas   = [](const Texture& texture, const glm::vec4& rotation, float intensity) {
        return glm::vec4{rotation.w, rotation.y, intensity, texture.IsRgba16f() ? 1.0f : 2.0f};
    };
    if (scene.environment_ && scene.environment_intensity_ > 0) {
        TraceEnvironment sampling{scene, stop};
        if (stop.stop_requested()) {
            return {};
        }
        packed.environment_ = scene.environment_;
        packed.shader_features_ |= TraceDeviceScene::environment_feature_;
        packed.environment_cdf_ = std::move(sampling).TakeDistribution();

        /*
         * Tag 3 carries constant RGB instead of the atlas quaternion and
         * gain. Keep the one-texel binding for the uniform-sphere PDF and
         * existing resource layouts. Only the radiance fetch is bypassed.
         */
        if (scene.uniform_environment_) {
            packed.view_[15] =
                glm::vec4{*scene.uniform_environment_ * scene.environment_intensity_, 3.f};
        } else {
            packed.view_[15] = atlas(
                *packed.environment_, scene.environment_rotation_, scene.environment_intensity_);
        }
    }
    if (scene.sky_) {
        packed.sky_ = scene.sky_;
        packed.shader_features_ |= TraceDeviceScene::sky_feature_;
        packed.view_[16] = atlas(*packed.sky_, scene.sky_rotation_, scene.sky_intensity_);
    }
    const auto punctual   = static_cast<unsigned>(lighting.camera_.w);
    const auto rectangles = static_cast<unsigned>(lighting.environment_.w);
    packed.light_count_   = punctual + rectangles;
    packed.lighting_.reserve(packed.light_count_ * 4);
    for (unsigned index = 0; index < punctual; ++index) {
        packed.lighting_.insert(
            packed.lighting_.end(),
            {
                lighting.lights_[index],
                lighting.energy_[index],
                lighting.cones_[index],
                glm::vec4{lighting.light_decay_[index / 4][index % 4], 0, 0, 0}
        });
    }
    if (rectangles) {
        packed.shader_features_ |= TraceDeviceScene::rect_light_feature_;
    }
    for (unsigned index = 0; index < rectangles; ++index) {
        // The scene collector puts area lights at the back of its uniform storage. Their
        // half-width occupies the W components and their half-height occupies the cone XYZ.
        const auto slot = SceneLighting::capacity_ - 1 - index;
        packed.lighting_.insert(
            packed.lighting_.end(),
            {
                lighting.lights_[slot],
                lighting.energy_[slot],
                lighting.cones_[slot],
                glm::vec4{0, 1, 0, 0}
        });
    }
    // Normals occupy the first plane. A second plane is needed only for authored vertex colors.
    // The fourth face word is the color plane offset, or zero for a white vertex tint.
    const auto vertexCount = scene.vertices_.size();
    if (vertexColors && vertexCount > packed.vertices_.max_size() / 2) {
        throw std::length_error("Trace vertex colors exceed addressable storage");
    }
    const auto uvBase = vertexColors ? vertexCount * 2 : vertexCount;
    /**
     * Empty geometry has no texture fetches or emitter hits. Avoid allocating
     * unused bindings for draws with a zero-length index range.
     */
    if (!extended || scene.faces_.empty()) {
        packed.vertices_.resize(uvBase);
    } else if (!PackTraceAttributes(scene, draws, packed, uvBase, stop, textureLimit)) {
        unsupported = "GPU material attributes exceed the record budget or use invalid textures";
        return {};
    }
    const bool ownersNeeded = packed.shader_features_ & TraceDeviceScene::occlusion_feature_;
    const bool boundsNeeded = !scene.shadow_bounds_.empty() && !scene.faces_.empty();
    if (ownersNeeded || boundsNeeded) {
        /*
         * A mesh may have several draw groups. A material index alone
         * cannot distinguish those groups from different mesh instances.
         * Keep exact float indices and leave existing attribute offsets intact.
         */
        constexpr std::size_t kLimit = 1u << 24;
        const auto            base   = packed.vertices_.size();
        const auto            count  = scene.draws_.size();
        const auto            stride = boundsNeeded ? 3u : 1u;
        if (base >= kLimit || count > (kLimit - base) / stride) {
            unsupported = "Visibility records exceed the GPU attribute address range";
            return {};
        }
        packed.view_[17].w = float(base);
        std::map<std::pair<std::uint64_t, std::size_t>, std::size_t> owners;
        packed.vertices_.resize(base + stride * count, glm::vec4{0});
        for (std::size_t i = 0; i < count; ++i) {
            if ((i & 4095u) == 0 && stop.stop_requested()) {
                return {};
            }
            auto& record = packed.vertices_[base + i];
            if (ownersNeeded) {
                const auto& draw  = scene.draws_[i];
                const auto  group = std::pair{draw.sort_id_, draw.object_instance_};
                record.x          = float(owners.try_emplace(group, i).first->second);
            }
            /*
             * Y is zero when no parallel exit is possible. A separate
             * tail keeps the one-row object stride and all existing bindings.
             */
            if (boundsNeeded) {
                const auto address            = base + count + 2 * i;
                record.y                      = float(address);
                packed.vertices_[address]     = {scene.shadow_bounds_[i][0], 0.f};
                packed.vertices_[address + 1] = {scene.shadow_bounds_[i][1], 0.f};
            }
        }
    }
    if (microfiber && !scene.faces_.empty()) {
        /*
         * Keep the fixed material stride. Each microfiber leaf points to the
         * same immutable tail of the attribute buffer via its unused F0 lane.
         * Test the offset before converting the integer address to a float.
         */
        const auto base = packed.vertices_.size();
        if (base > (1u << 24) - kSheenData.size()) {
            unsupported = "Sheen coefficients exceed the GPU attribute address range";
            return {};
        }
        packed.vertices_.insert(packed.vertices_.end(), kSheenData.begin(), kSheenData.end());
        for (std::size_t i = 0; i < packed.materials_.size(); i += 5) {
            if (packed.materials_[i + 2].w == 11.f) {
                packed.materials_[i + 1].x = static_cast<float>(base);
            }
        }
    }
    for (std::size_t index = 0; index < scene.vertices_.size(); ++index) {
        if ((index & 4095u) == 0 && stop.stop_requested()) {
            return {};
        }
        const auto& vertex = scene.vertices_[index];
        const float curvature =
            index < scene.mesh_topology_.size() ? scene.mesh_topology_[index].x : 0.f;
        packed.vertices_[index] = {vertex.normal_, curvature};
        if (vertexColors) {
            packed.vertices_[vertexCount + index] = vertex.color_;
        }
    }
    packed.faces_.reserve(scene.faces_.size() * 2);
    for (std::size_t index = 0; index < scene.faces_.size(); ++index) {
        if ((index & 4095u) == 0 && stop.stop_requested()) {
            return {};
        }
        const auto& face = scene.faces_[index];
        packed.faces_.push_back(
            {face.vertices_[0], face.vertices_[1], face.vertices_[2], face.draw_});
        packed.faces_.push_back(
            {std::bit_cast<std::uint32_t>(face.normal_.x),
             std::bit_cast<std::uint32_t>(face.normal_.y),
             std::bit_cast<std::uint32_t>(face.normal_.z),
             vertexColors && !scene.draws_[face.draw_].color_binding_ &&
                     !scene.draws_[face.draw_].geometry_->Colors().empty()
                 ? static_cast<std::uint32_t>(vertexCount)
                 : 0u});
    }
    if (nullBoundaries && !PackVolumeDistributions(draws, packed.materials_)) {
        unsupported = "Volume phase lists exceed the GPU material address range";
        return {};
    }
    return packed;
}

/**
 * @brief Measure or upload the packed path inputs and immutable GGX grids.
 * @param scene Captured device records borrowed for this call.
 * @param destination Empty to query the size, or writable mapped storage.
 * @return Total storage requirement in bytes.
 * @throws std::length_error If offsets overflow or the supplied destination is too small.
 */
std::size_t PackTraceDeviceStorage(
    const TraceDeviceScene& scene,
    std::span<std::byte>    destination) {
    const TraceStorageLayout layout{scene};
    if (destination.empty()) {
        return layout.bytes_;
    }
    if (destination.size() < layout.bytes_) {
        throw std::length_error("Trace scene storage is too small");
    }

    /*
     * Copy constants directly into the mapped destination, avoiding a second
     * copy of either the GGX table or the complete packed scene.
     */
    const auto& header = layout.header_;
    const auto& parts  = layout.parts_;
    const auto  film   = layout.film_;
    const auto  energy = layout.energy_;
    std::memcpy(destination.data(), header.data(), sizeof(header));
    std::memcpy(destination.data() + sizeof(header), film.data(), film.size());
    std::memcpy(
        destination.data() + sizeof(std::uint32_t) * header[0] + parts[0].size(),
        energy.data(),
        energy.size());
    for (std::size_t i = 0; i < parts.size(); ++i) {
        if (!parts[i].empty()) {
            std::memcpy(
                destination.data() + sizeof(std::uint32_t) * header[i],
                parts[i].data(),
                parts[i].size());
        }
    }
    return layout.bytes_;
}

/**
 * @brief Accumulate each downloaded sample sum into its frame pixel.
 * @param tile First pixel in the render target.
 * @param extent Size of the clipped tile.
 * @param frameWidth Number of pixels per complete scanline.
 * @param sums Consecutive row-major values borrowed during accumulation.
 * @param pixels Destination for the full progressive image.
 */
void AccumulateTraceDeviceTile(
    std::size_t      tile,
    PixelSize        extent,
    unsigned         frameWidth,
    const glm::vec4* sums,
    std::span<Color> pixels) {
    for (int y = 0; y < extent.height_; ++y) {
        auto row = pixels.subspan(tile + static_cast<std::size_t>(y) * frameWidth, extent.width_);
        for (auto& pixel : row) {
            pixel.r_ += sums->x;
            pixel.g_ += sums->y;
            pixel.b_ += sums->z;
            pixel.a_ += sums->w;
            ++sums;
        }
    }
}

}  // namespace XOS::Nerion::Detail
