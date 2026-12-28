/**
 * @file lit-material.cc
 * @brief Translate published forward material factors to D3D12 shader inputs.
 */

#include "lit-material.h"
#include "../../inspect-uniforms.h"
#include "../../raster-instance.h"

namespace XOS::Nerion::Detail::D3D {

/**
 * @brief Check that the selected material only uses implemented forward surface inputs.
 * @param material Material as published by the scene.
 * @return Whether the draw uses the forward geometry and material bindings.
 */
bool UsesForwardSurface(const MeshMaterial& material) {
    /*
     * Camera-relative materials and transparent shadow receivers share the deformed
     * surface layout without requiring direct lighting on the mesh.
     */
    if (!material.Lit() && !material.ViewShaded() && !material.Shadow()) {
        if (material.UsesSurfaceShader()) {
            throw std::runtime_error("D3D12 does not yet implement this material model");
        }
        return false;
    }

    return true;
}

/**
 * @brief Use the same texture binding for normal and bump shading.
 * @param material Immutable forward shading inputs.
 * @return Material-owned map. The height map is used only in the absence of normal data.
 */
const std::shared_ptr<const Texture>& SurfaceDetail(const MeshMaterial& material) noexcept {
    const auto& surface = material.ForwardSurface();
    return surface.normal_map_ ? surface.normal_map_ : surface.bump_map_;
}

/**
 * @brief Gather forward images with shared slots for mutually exclusive surface models.
 * @param material Render state consumed by the current draw.
 * @param cubeActive Whether the Lambert shader needs to sample its cube strength.
 * @return Borrowed map pointers in the same order as the fragment shader.
 */
LitMaps SurfaceMaps(const MeshMaterial& material, bool cubeActive) noexcept {
    const auto& surface  = material.ForwardSurface();
    const auto* standard = material.Standard();
    const auto* phong    = material.Phong();
    const auto* diffuse  = material.Diffuse();
    const auto* toon     = material.Toon();
    const auto* matcap   = material.Matcap();
    const auto* ao       = standard                                     ? &standard->ao_map_
                           : phong && phong->ao_map_intensity_ != 0     ? &phong->ao_map_
                           : diffuse && diffuse->ao_map_intensity_ != 0 ? &diffuse->ao_map_
                                                                        : nullptr;
    const auto* light    = phong && phong->light_map_intensity_ != 0       ? &phong->light_map_
                           : diffuse && diffuse->light_map_intensity_ != 0 ? &diffuse->light_map_
                                                                           : nullptr;
    /*
     * The property slot has one meaning per shader family. A Matcap image uses disk
     * coordinates, and Toon addresses its ramp by light angle instead of mesh UV.
     */
    const auto* properties = standard                ? &standard->metallic_roughness_map_
                             : phong                 ? &phong->specular_map_
                             : toon                  ? &toon->gradient_map_
                             : matcap                ? &matcap->matcap_
                             : diffuse && cubeActive ? &diffuse->specular_map_
                                                     : nullptr;
    return {
        &SurfaceDetail(material),
        properties,
        ao,
        &surface.emissive_map_,
        standard ? &standard->specular_intensity_map_ : light,
        standard ? &standard->specular_color_map_ : &material.AlphaMap(),
        material.Transmissive() ? &standard->transmission_map_ : nullptr,
        material.Transmissive() ? &standard->thickness_map_ : nullptr,
        &surface.displacement_map_};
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
 * @brief Resolve the authored height transform using the geometry's available channels.
 * @param surface Surface responsible for the displacement scale, bias and source image.
 * @param secondary Whether any secondary UV channels are present.
 * @return Scale and bias followed by the two rows used for the vertex texture lookup.
 */
std::array<glm::vec4, 3> PackVertexHeight(const MeshLitParameters& surface, bool secondary) {
    const auto uv = PackTextureUv(surface.displacement_map_, secondary);
    return {
        glm::vec4{surface.displacement_scale_, surface.displacement_bias_, 0, 0},
        uv[0], uv[1]
    };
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
    /*
     * Mirrored edges still reverse the tangent basis, but lines have no back face.
     */
    const bool  wireframe = draw.Wireframe();
    const float winding   = mirrored ? (wireframe ? -1.0f : 1.0f) : 0.0f;
    LitMaterial result{
        .model_    = draw.model_,
        .normal_   = RasterNormalMatrix(draw.model_),
        .emission_ = {emissive, lit.alpha_test_},
        .surface_  = {0, 0, 0, 0},
        .specular_ = {0, 0, 0, 0},
        .raster_   = {material.Opacity(), 0, winding, float(material.transparent_)}
    };
    const auto* standard   = material.Standard();
    const bool  bump       = !lit.normal_map_ && bool(lit.bump_map_);
    result.map_parameters_ = {
        bump ? lit.bump_scale_ : lit.normal_scale_.x_,
        lit.normal_scale_.y_,
        standard ? std::clamp(standard->ao_map_intensity_, 0.0f, 1.0f) : 0.0f,
        bump ? 2.0f : float(lit.normal_map_space_ == NormalMapSpace::OBJECT)};
    const bool secondary = !draw.geometry_->SecondaryUvs().empty();
    for (unsigned slot = 0; slot < LitMaterial::map_count_; ++slot) {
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
        /*
         * Derive normals in the fragment stage from deformed positions.
         */
        result.raster_.y = float(standard->flat_shaded_);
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
        result.surface_.x = phong->light_map_intensity_;
        result.surface_.w = 2;
        result.specular_  = {tint.r_, tint.g_, tint.b_, std::max(0.0001f, phong->shininess_)};
        result.raster_.y  = float(phong->flat_shaded_);
        result.map_parameters_.z = phong->ao_map_intensity_;
    } else if (const auto* diffuse = material.Diffuse()) {
        result.surface_.x        = diffuse->light_map_intensity_;
        result.raster_.y         = float(diffuse->flat_shaded_);
        result.map_parameters_.z = diffuse->ao_map_intensity_;
    } else if (const auto* inspect = material.Inspect()) {
        /*
         * The view-space PSO dispatches from the same material row as the other backends.
         */
        result.surface_  = InspectUniforms(*inspect, material.Transparent());
        result.raster_.y = float(inspect->flat_shaded_);
    } else if (const auto* matcap = material.Matcap()) {
        result.raster_.y = float(matcap->flat_shaded_);
    } else if (const auto* normal = material.Normal()) {
        result.raster_.y = float(normal->flat_shaded_);
    }
    /*
     * Flat face derivatives need a filled polygon. Use the original interpolated
     * vertex normals for the wireframe. A negative value also distinguishes
     * lines from smooth triangles when the MSAA raster is reflected.
     */
    if (wireframe) {
        result.raster_.y = -1.0f;
    }
    return result;
}

}  // namespace XOS::Nerion::Detail::D3D
