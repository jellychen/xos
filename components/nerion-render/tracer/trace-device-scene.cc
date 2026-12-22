/**
 * @file trace-device-scene.cc
 * @brief Translate fixed Nerion material parameters into GPU path records.
 */

#include "trace-device-scene.h"
#include "trace-environment.h"
#include "trace-ggx.h"
#include "trace-device-attributes.h"
#include "../svm/closure-set.h"
#include "../svm/conductor.h"
#include "../svm/geometry-fields.h"

#include <glm/common.hpp>
#include <glm/vector_relational.hpp>

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>
#include <stdexcept>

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
         * Opaque materials use the free blue absorption component for uniform
         * diffuse roughness. Transmission retains all three attenuation coefficients.
         */
        if (standard->transmission_ <= 0) {
            absorption.z = std::clamp(standard->diffuse_roughness_, 0.f, 1.f);
        }
        const auto sheen = Rgb(standard->sheen_color_);
        if (standard->iridescence_ > 0) {
            unsupported = "GPU tracing does not support thin-film interference";
            return {};
        }
        if (glm::any(glm::greaterThan(sheen, glm::vec3{0}))) {
            unsupported = "GPU tracing does not support the sheen lobe";
            return {};
        }
        if (standard->specular_color_map_ || standard->specular_intensity_map_ ||
            standard->ao_map_) {
            unsupported = "GPU tracing does not support separate specular or occlusion maps";
            return {};
        }
        const bool refraction = IsRefraction(standard->microfacet_);
        if (standard->transmission_ > 0 &&
            ((!refraction && standard->metallic_roughness_map_) || standard->thickness_map_ ||
             standard->transmission_map_ || standard->dispersion_ > 0)) {
            unsupported = "GPU tracing requires uniform transmission parameters without dispersion";
            return {};
        }
        const auto ior =
            refraction ? std::max(standard->ior_, 1.e-5f) : std::clamp(standard->ior_, 1.0f, 3.0f);
        const auto f0 = (ior - 1) / (ior + 1);
        tint.w        = std::clamp(
            standard->roughness_, refraction || IsToon(standard->microfacet_) ? 0.f : 0.015f, 1.0f);
        specular = {
            glm::clamp(
                f0 * f0 * standard->specular_intensity_ * Rgb(standard->specular_color_),
                0.0f,
                1.0f),
            std::clamp(standard->metalness_, 0.0f, 1.0f)};
        const auto transmission =
            (1 - specular.w) * std::clamp(standard->transmission_, 0.0f, 1.0f);
        const auto thin = !(standard->thickness_ > 0);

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
         * Retain the metallic edge tint even if the dielectric level is zero.
         */
        if (standard->conductor_) {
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
         */
        kind = standard->closures_                                             ? 4u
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
     */
    const auto scattering = parameters && kind == 2u
                                ? (static_cast<unsigned>(parameters->microfacet_) << 5) |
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
    const TraceScene& scene,
    TraceStopToken    stop,
    TraceBackend      backend,
    std::string_view& unsupported,
    unsigned          textureLimit) {
    if (stop.stop_requested()) {
        return {};
    }
    if (!scene.planes_.empty() || scene.local_clipping_) {
        unsupported = "GPU integration does not support scene or local clipping planes";
        return {};
    }
    const bool supportsRoughDiffuse =
        backend == TraceBackend::WEBGPU_COMPUTE || backend == TraceBackend::METAL_COMPUTE ||
        backend == TraceBackend::METAL_RAY_TRACING || backend == TraceBackend::VULKAN_COMPUTE ||
        backend == TraceBackend::VULKAN_RAY_TRACING;
    const auto&      lighting = scene.lighting_;
    TraceDeviceScene packed;
    packed.film_ = scene.film_;
    bool vertexColors{};
    bool extended{};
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
    packed.materials_.reserve(draws.size() * 5);
    for (const auto& draw : draws) {
        if (stop.stop_requested()) {
            return {};
        }
        if (const auto* parameters = draw.Material().Standard();
            parameters && parameters->view_response_) {
            if (parameters->transmission_ > 0 && !IsRefraction(parameters->microfacet_) &&
                parameters->view_response_->Active(ViewResponse::METALNESS)) {
                unsupported = "Dynamic metalness needs a per-hit transmission weight";
                return {};
            }
        }
        if (const auto* surface = draw.Material().Standard();
            surface && surface->diffuse_roughness_ > 0 &&
            (!supportsRoughDiffuse || surface->diffuse_roughness_map_ ||
             surface->transmission_ > 0)) {
            unsupported = "The selected GPU integrator cannot represent this rough diffuse lobe";
            return {};
        }
        extended |= NeedsTraceAttributes(draw);
        const auto material = PackDeviceTraceMaterial(draw, unsupported);
        if (!material) {
            return {};
        }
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
     * The final camera row precedes the energy lookup. A zero film step
     * keeps ordinary paths out of the differential calculation.
     */
    if (scene.geometry_fields_ & kWireframeField) {
        packed.view_[17] = {scene.film_step_, 0, 0};
    }
    const auto atlas = [](const Texture& texture, const glm::vec4& rotation, float intensity) {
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
    static_assert(sizeof(glm::vec4) == 16 && sizeof(glm::uvec4) == 16);
    const std::array<const Texture*, 2> atlases{scene.environment_.get(), scene.sky_.get()};
    const bool                          sharedAtlas = atlases[0] && atlases[0] == atlases[1];
    const std::array<std::span<const std::byte>, 8> parts{
        std::as_bytes(std::span{scene.view_}),
        std::as_bytes(std::span{scene.vertices_}),
        std::as_bytes(std::span{scene.faces_}),
        std::as_bytes(std::span{scene.materials_}),
        std::as_bytes(std::span{scene.lighting_}),
        std::as_bytes(std::span{scene.environment_cdf_}),
        atlases[0] ? atlases[0]->PixelBytes() : std::span<const std::byte>{},
        atlases[1] && !sharedAtlas ? atlases[1]->PixelBytes() : std::span<const std::byte>{}};

    /*
     * Append constant grid data to the first section directly in the device staging buffer.
     */
    const auto energy = std::as_bytes(TraceGgxEnergy());

    // Word offsets for each section, followed by the atlas (width, height) pairs.
    std::array<std::uint32_t, 12> header{};
    /*
     * Store the film plane just before the camera. The section directory keeps
     * every subsequent offset independent of the selected camera sample count.
     */
    static_assert(sizeof(glm::vec2) == 8);
    const auto film  = std::as_bytes(scene.film_.Data());
    auto       bytes = sizeof(header) + film.size();
    for (std::size_t i = 0; i < parts.size(); ++i) {
        if (parts[i].size() > UINT32_MAX - bytes) {
            throw std::length_error("Trace input exceeds four gigabytes of GPU storage");
        }
        header[i] = static_cast<std::uint32_t>(bytes / sizeof(std::uint32_t));
        bytes += parts[i].size();
        if (i == 0) {
            bytes += energy.size();
        }
    }
    if (destination.empty()) {
        return bytes;
    }
    if (destination.size() < bytes) {
        throw std::length_error("Trace scene storage is too small");
    }
    if (sharedAtlas) {
        header[7] = header[6];
    }
    for (std::size_t i = 0; i < atlases.size(); ++i) {
        if (atlases[i]) {
            const auto size   = atlases[i]->GetImage().size_;
            header[8 + i * 2] = size.width_;
            header[9 + i * 2] = size.height_;
        }
    }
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
    return bytes;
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
