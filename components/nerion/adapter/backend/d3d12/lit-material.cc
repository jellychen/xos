/**
 * @file lit-material.cc
 * @brief Translate published Standard, Phong and Lambert factors to D3D12 shader inputs.
 */

#include "lit-material.h"
#include "../../raster-instance.h"

namespace XOS::Nerion::Detail::D3D {

/**
 * @brief Check that the selected lit material only uses the implemented surface inputs.
 * @param material Material as published by the scene.
 * @return Whether the forward shader needs surface lighting.
 */
bool UsesLighting(const MeshMaterial& material) {
    const auto* standard = material.Standard();
    const auto* phong    = material.Phong();
    const auto* lambert  = material.Lambert();
    if (material.Shadow()) {
        /*
         * Shadow receivers use the lit vertex layout and the shadow atlas, but their
         * fragment color comes entirely from shadow coverage.
         */
        return true;
    }
    if (!standard && !phong && !lambert) {
        if (material.UsesSurfaceShader()) {
            throw std::runtime_error("D3D12 does not yet implement this material model");
        }
        return false;
    }

    /*
     * These features need extra texture bindings, optical lobes or an auxiliary image pass.
     * Reject them before command recording until their native implementation is available.
     */
    const auto& surface     = material.ForwardSurface();
    const auto* environment = material.EnvironmentParameters();
    if (surface.bump_map_ || surface.displacement_map_ || material.AlphaMap() ||
        (environment && environment->env_map_) ||
        (standard && (standard->anisotropy_ != 0 || standard->diffuse_roughness_ != 0 ||
                      standard->diffuse_roughness_map_)) ||
        (phong && (phong->specular_map_ || phong->light_map_ || phong->ao_map_)) ||
        (lambert && (lambert->specular_map_ || lambert->light_map_ || lambert->ao_map_))) {
        throw std::runtime_error(
            "D3D12 does not yet implement the requested surface maps or optical lobes");
    }
    return true;
}

/**
 * @brief Borrow normal and emissive maps for common lit materials and PBR maps for Standard.
 * @param material Render state consumed by the current draw.
 * @return Borrowed map pointers in the same order as the fragment shader.
 */
LitMaps SurfaceMaps(const MeshMaterial& material) noexcept {
    const auto& surface  = material.ForwardSurface();
    const auto* standard = material.Standard();
    return {
        &surface.normal_map_,
        standard ? &standard->metallic_roughness_map_ : nullptr,
        standard ? &standard->ao_map_ : nullptr,
        &surface.emissive_map_,
        standard ? &standard->specular_intensity_map_ : nullptr,
        standard ? &standard->specular_color_map_ : nullptr,
        material.Transmissive() ? &standard->transmission_map_ : nullptr,
        material.Transmissive() ? &standard->thickness_map_ : nullptr};
}

/**
 * @brief Skip coating variants when the authored factor is zero or invalid.
 * @param material Immutable material shared by the current draw.
 * @return Borrowed Standard parameters for an active layer.
 */
const MeshStandardParameters* ActiveClearcoat(const MeshMaterial& material) noexcept {
    const auto* standard = material.Standard();
    return standard && standard->clearcoat_ > 0 ? standard : nullptr;
}

/**
 * @brief Return the three independent material maps sampled by the coating shader.
 * @param material Standard parameters of the active coating.
 * @return Borrowed bindings for strength, roughness and normal samples.
 */
CoatMaps ClearcoatMaps(const MeshStandardParameters& material) noexcept {
    return {
        &material.clearcoat_map_,
        &material.clearcoat_roughness_map_,
        &material.clearcoat_normal_map_};
}

/**
 * @brief Use image identity so coordinate views can bind the same native table.
 * @param maps Immutable bindings in fragment order.
 * @return Identities valid throughout the frame recording.
 */
CoreImageKey CoreImages(const LitMaps& maps) noexcept {
    CoreImageKey key{};
    for (std::size_t slot = 0; slot < key.size(); ++slot) {
        if (maps[slot] && *maps[slot]) {
            key[slot] = reinterpret_cast<std::uintptr_t>(Texture::ImageSource(*maps[slot]).get());
        }
    }
    return key;
}

/**
 * @brief Extract the same scalar factors the Metal forward shader reads.
 * @param draw Current scene draw and published material.
 * @param mirrored True if the model swaps front and rear faces.
 * @param maps Core maps for this material, in binding order.
 * @param coat Active coating or null if the surface has no coating contribution.
 * @return Per-instance forward shader data.
 */
LitMaterial PackLighting(
    const Draw&                   draw,
    bool                          mirrored,
    const LitMaps&                maps,
    const MeshStandardParameters* coat) {
    const auto& material = draw.Material();
    const auto& lit      = material.ForwardSurface();
    const auto  emissive =
        glm::vec3{lit.emissive_.r_, lit.emissive_.g_, lit.emissive_.b_} * lit.emissive_intensity_;
    LitMaterial result{
        .model_    = draw.model_,
        .normal_   = RasterNormalMatrix(draw.model_),
        .emission_ = {emissive, lit.alpha_test_},
        .surface_  = {0, 0, 0, 0},
        .specular_ = {0, 0, 0, 0},
        .raster_   = {material.Opacity(), 0, float(mirrored), float(material.transparent_)}
    };
    const auto* standard   = material.Standard();
    result.map_parameters_ = {
        lit.normal_scale_.x_,
        lit.normal_scale_.y_,
        standard ? std::clamp(standard->ao_map_intensity_, 0.0f, 1.0f) : 0.0f,
        float(lit.normal_map_space_ == NormalMapSpace::OBJECT)};
    const bool secondary = !draw.geometry_->SecondaryUvs().empty();
    for (unsigned slot = 0; slot < maps.size(); ++slot) {
        if (maps[slot] && *maps[slot]) {
            result.maps_[slot]        = 1;
            result.coordinates_[slot] = PackTextureUv(*maps[slot], secondary);
        }
    }
    if (coat) {
        /*
         * The coating has an independent tangent-space normal and may use a different UV
         * channel for each map. Geometry without UV1 through UV3 follows the usual fallback.
         */
        result.coat_ = {
            coat->clearcoat_,
            coat->clearcoat_roughness_,
            coat->clearcoat_normal_scale_.x_,
            coat->clearcoat_normal_scale_.y_};
        const auto mapBindings = ClearcoatMaps(*coat);
        for (std::size_t slot = 0; slot < mapBindings.size(); ++slot) {
            if (*mapBindings[slot]) {
                result.coat_maps_[slot]        = 1;
                result.coat_coordinates_[slot] = PackTextureUv(*mapBindings[slot], secondary);
            }
        }
    }
    if (standard) {
        const bool  legacyIor = standard->ior_ == 0;
        const auto  ior       = legacyIor ? 1e6f : std::max(1.0f, standard->ior_);
        const auto  amplitude = legacyIor ? 1.0f : 1.0f - 2.0f / (ior + 1.0f);
        const auto& tint      = standard->specular_color_;
        result.surface_  = {standard->roughness_, standard->metalness_, amplitude * amplitude, 1};
        result.specular_ = {
            tint.r_, tint.g_, tint.b_, std::clamp(standard->specular_intensity_, 0.0f, 1.0f)};
        if (material.Transmissive()) {
            /*
             * Thickness follows the model scale, while absorption uses world-space distance.
             * A legacy zero IOR represents a single, nearly normal-incidence ray.
             */
            const float distance = standard->attenuation_distance_;
            const auto& color    = standard->attenuation_color_;
            const auto  spread   = legacyIor ? 0.0f : (ior - 1.0f) * 0.025f * standard->dispersion_;
            result.volume_       = {
                standard->transmission_,
                std::max(0.0f, standard->thickness_),
                ior,
                distance > 0.0f ? 1.0f / distance : 0.0f};
            result.absorption_  = {color.r_, color.g_, color.b_, std::max(0.0f, spread)};
            result.model_scale_ = {
                glm::length(glm::vec3(draw.model_[0])),
                glm::length(glm::vec3(draw.model_[1])),
                glm::length(glm::vec3(draw.model_[2])),
                0.0f};
        }
    } else if (const auto* phong = material.Phong()) {
        const auto& tint  = phong->specular_;
        result.surface_.w = 2;
        result.specular_  = {tint.r_, tint.g_, tint.b_, std::max(0.0001f, phong->shininess_)};
        result.raster_.y  = float(phong->flat_shaded_);
    } else if (const auto* lambert = material.Lambert()) {
        result.raster_.y = float(lambert->flat_shaded_);
    } else if (const auto* normal = material.Normal()) {
        result.raster_.y = float(normal->flat_shaded_);
    }
    return result;
}

}  // namespace XOS::Nerion::Detail::D3D
