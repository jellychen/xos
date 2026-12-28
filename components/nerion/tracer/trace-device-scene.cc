/**
 * @file trace-device-scene.cc
 * @brief Translate fixed Nerion material parameters into GPU path records.
 */

#include "trace-device-scene.h"
#include "trace-environment.h"
#include "trace-device-attributes.h"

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
 * @param features Accumulated requirements for the scene's material layout.
 * @return Material records matching the device PathMaterial structure.
 */
std::optional<std::array<glm::vec4, 5>> PackDeviceTraceMaterial(
    const Draw& draw,
    unsigned&   features) {
    const auto& material = draw.Material();
    if (material.AlphaMap()) {
        return {};
    }
    const auto* surface = material.Surface();
    const auto  cutoff  = surface ? surface->alpha_test_ : material.UnlitAlphaThreshold();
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
         * Keep all texture multipliers independent. In particular, a metallic map can
         * restore transmission even if the uniform metal fraction is one.
         */
        const bool mappedMetal = bool(standard->metallic_roughness_map_);
        const bool mappedTransmission =
            standard->transmission_ > 0 && (mappedMetal || standard->transmission_map_);
        if (HasTraceStandardMaps(draw)) {
            features |= TraceDeviceScene::standard_maps_feature_;
        }

        /*
         * Plain opaque coatings reuse the absorption lanes. Transmission needs those
         * lanes for extinction, and mapped substrates need a separate coating normal.
         * Use independent records for both layers.
         */
        if (standard->clearcoat_ > 0) {
            if (standard->clearcoat_normal_map_) {
                return {};
            }
            if (standard->transmission_ > 0 || standard->normal_map_ || standard->bump_map_) {
                features |= TraceDeviceScene::layered_coat_feature_;
            } else {
                absorption.x = std::clamp(standard->clearcoat_, 0.0f, 1.0f);
                absorption.y = std::clamp(standard->clearcoat_roughness_, 0.015f, 1.0f);
            }
        }
        if (standard->anisotropy_ > 0) {
            features |= TraceDeviceScene::anisotropy_feature_;
        }
        if (standard->diffuse_roughness_ > 0) {
            features |= TraceDeviceScene::rough_diffuse_feature_;
        }

        const auto sheen = Rgb(standard->sheen_color_);
        if (standard->specular_color_map_ || standard->specular_intensity_map_ ||
            standard->iridescence_ > 0 || glm::any(glm::greaterThan(sheen, glm::vec3{0})) ||
            (standard->transmission_ > 0 && standard->dispersion_ > 0)) {
            return {};
        }
        const auto ior = std::clamp(standard->ior_, 1.0f, 3.0f);
        const auto f0  = (ior - 1) / (ior + 1);
        tint.w =
            mappedMetal ? standard->roughness_ : std::clamp(standard->roughness_, 0.015f, 1.0f);
        specular = {
            glm::clamp(
                f0 * f0 * standard->specular_intensity_ * Rgb(standard->specular_color_),
                0.0f,
                1.0f),
            mappedMetal ? standard->metalness_ : std::clamp(standard->metalness_, 0.0f, 1.0f)};
        const auto transmission =
            mappedTransmission ? standard->transmission_
                               : (1 - specular.w) * std::clamp(standard->transmission_, 0.0f, 1.0f);
        const auto thin                = !(standard->thickness_ > 0);
        optical                        = {transmission, ior, float(thin), 0};
        const auto attenuationDistance = standard->attenuation_distance_;
        if (transmission > 0 && !thin && attenuationDistance > 0 &&
            std::isfinite(attenuationDistance)) {
            absorption = {
                -glm::log(glm::clamp(Rgb(standard->attenuation_color_), 1e-6f, 1.0f)) /
                    attenuationDistance,
                0};
        }
        kind = 2;
    } else if (const auto* phong = material.Phong()) {
        if (phong->light_map_ || phong->ao_map_) {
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
            return {};
        }
        flat = diffuse->flat_shaded_;
        kind = toon ? 3 : 1;
    } else if (
        material.UsesSurfaceShader() || material.unlit_.light_map_ || material.unlit_.ao_map_ ||
        material.unlit_.environment_.env_map_) {
        return {};
    }
    const auto side  = material.Transmissive() ? MaterialSide::DOUBLE : material.Side();
    const auto flags = static_cast<unsigned>(side) | (flat ? 4u : 0u) | (blend ? 8u : 0u);
    return std::array{
        tint,
        specular,
        glm::vec4{threshold, coverage, float(flags), float(kind)},
        optical,
        absorption
    };
}

/**
 * @brief Widen material records after shared texture packing has filled the five base vectors.
 * @param scene Draws with the original scalar material controls.
 * @param packed Material stream and feature mask for this job.
 * @param tangentBase Optional world-space tangent plane in the vertex buffer.
 * @param stop Cancellation checked between blocks of draws.
 */
void ExpandTraceMaterials(
    const TraceScene& scene,
    TraceDeviceScene& packed,
    std::size_t       tangentBase,
    TraceStopToken    stop) {
    /*
     * Move from the back so the wider output never overwrites unread records.
     * The offset is stored as raw bits to keep large vertex indices exact.
     */
    auto& materials = packed.materials_;
    materials.resize(scene.draws_.size() * 7);
    for (auto end = scene.draws_.size(); end > 0; --end) {
        if ((end & 1023u) == 0 && stop.stop_requested()) {
            return;
        }
        const auto i      = end - 1;
        auto*      record = materials.data() + 7 * i;
        if (i != 0) {
            std::copy_backward(materials.data() + 5 * i, materials.data() + 5 * end, record + 5);
        }
        record[5] = {};
        record[6] = {};
        if (const auto* standard = scene.draws_[i].Material().Standard()) {
            const auto angle = standard->anisotropy_rotation_;
            record[5]        = {
                standard->diffuse_roughness_map_
                           ? standard->diffuse_roughness_
                           : std::clamp(standard->diffuse_roughness_, 0.0f, 1.0f),
                standard->anisotropy_map_ ? standard->anisotropy_
                                          : std::clamp(standard->anisotropy_, 0.0f, 1.0f),
                standard->anisotropy_map_ ? angle : std::cos(angle),
                std::sin(angle)};
            record[6] = {
                standard->clearcoat_ > 0 && standard->clearcoat_map_
                    ? standard->clearcoat_
                    : std::clamp(standard->clearcoat_, 0.0f, 1.0f),
                standard->clearcoat_roughness_map_
                    ? standard->clearcoat_roughness_
                    : std::clamp(standard->clearcoat_roughness_, 0.015f, 1.0f),
                std::bit_cast<float>(static_cast<std::uint32_t>(tangentBase)),
                standard->ao_map_intensity_};
        }
    }
}

}  // namespace

/**
 * @brief Convert the shared capture into immutable inputs for the GPU transport kernels.
 * @param scene Prepared scene including material and lighting records.
 * @param stop Cancellation during packing.
 * @param unsupported Diagnostic on the first unsupported scene feature, if any.
 * @return Shared inputs for compatible device backends.
 */
std::optional<TraceDeviceScene>
PackTraceDeviceScene(const TraceScene& scene, TraceStopToken stop, std::string_view& unsupported) {
    if (stop.stop_requested()) {
        return {};
    }
    if (!scene.planes_.empty() || scene.local_clipping_) {
        unsupported = "GPU integration does not support scene or local clipping planes";
        return {};
    }
    const auto&      lighting = scene.lighting_;
    TraceDeviceScene packed;
    bool             vertexColors{};
    bool             extended{};
    packed.materials_.reserve(scene.draws_.size() * 5);
    for (const auto& draw : scene.draws_) {
        if (stop.stop_requested()) {
            return {};
        }
        extended |= NeedsTraceAttributes(draw);
        const auto material = PackDeviceTraceMaterial(draw, packed.shader_features_);
        if (!material) {
            unsupported =
                "GPU integration does not support a texture or "
                "shading lobe used by a scene material";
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
        glm::vec4{scene.right_, float(scene.orthographic_)},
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
    if (scene.ggx_) {
        std::ranges::copy(*scene.ggx_, packed.view_.begin() + 17);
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
        packed.view_[15] =
            atlas(*packed.environment_, scene.environment_rotation_, scene.environment_intensity_);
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
    const auto  uvBase = vertexColors ? vertexCount * 2 : vertexCount;
    std::size_t tangentBase{};

    /**
     * Empty geometry has no texture fetches or emitter hits. Avoid allocating
     * unused bindings for draws with a zero-length index range.
     */
    if ((!extended && !(packed.shader_features_ & TraceDeviceScene::standard_maps_feature_)) ||
        scene.faces_.empty()) {
        packed.vertices_.resize(uvBase);
    } else if (!PackTraceAttributes(scene, packed, uvBase, stop, tangentBase)) {
        unsupported = "GPU material attributes exceed the record budget or require non-RGBA8 data";
        return {};
    }

    /*
     * Anisotropy reuses the normal map's tangent plane. If the mesh has no
     * authored tangents, derive a frame from the normal without uploading zeros.
     */
    const bool addTangents =
        !tangentBase && (packed.shader_features_ & TraceDeviceScene::anisotropy_feature_);
    for (std::size_t index = 0; index < scene.vertices_.size(); ++index) {
        if ((index & 4095u) == 0 && stop.stop_requested()) {
            return {};
        }
        const auto& vertex      = scene.vertices_[index];
        packed.vertices_[index] = {vertex.normal_, 0};
        if (vertexColors) {
            packed.vertices_[vertexCount + index] = vertex.color_;
        }
        if (addTangents && vertex.tangent_ != glm::vec3{}) {
            if (!tangentBase) {
                tangentBase = packed.vertices_.size();
                if (tangentBase > UINT32_MAX || vertexCount > UINT32_MAX - tangentBase) {
                    unsupported = "Trace tangents exceed the device vertex address range";
                    return {};
                }
                packed.vertices_.resize(tangentBase + vertexCount, glm::vec4{0});
            }
            packed.vertices_[tangentBase + index] = {vertex.tangent_, 0};
        }
    }
    if (packed.shader_features_ & TraceDeviceScene::extended_lobes_) {
        ExpandTraceMaterials(scene, packed, tangentBase, stop);
        if (stop.stop_requested()) {
            return {};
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
             vertexColors && !scene.draws_[face.draw_].geometry_->Colors().empty()
                 ? static_cast<std::uint32_t>(vertexCount)
                 : 0u});
    }
    return packed;
}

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
    // Word offsets for each section, followed by the atlas (width, height) pairs.
    std::array<std::uint32_t, 12> header{};
    auto                          bytes = sizeof(header);
    for (std::size_t i = 0; i < parts.size(); ++i) {
        if (parts[i].size() > UINT32_MAX - bytes) {
            throw std::length_error("Trace input exceeds four gigabytes of GPU storage");
        }
        header[i] = static_cast<std::uint32_t>(bytes / sizeof(std::uint32_t));
        bytes += parts[i].size();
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
