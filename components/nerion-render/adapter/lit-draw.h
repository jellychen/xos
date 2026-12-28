/**
 * @file lit-draw.h
 * @brief Translates public material settings into the three backend shader interfaces.
 */

#ifndef NXR_RENDER_ADAPTER_LIT_DRAW_H
#define NXR_RENDER_ADAPTER_LIT_DRAW_H

#include "draw.h"
#include "generated-frame.h"
#include "../scene/ibl/rotation.h"
#include "material-cube-uniforms.h"
#include "material-data-layout.h"
#include "raster-instance.h"
#include "texture-uv.h"

#include <glm/gtc/matrix_inverse.hpp>
#include <glm/geometric.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <span>

namespace XOS::Nerion::Detail {

/**
 * @brief Packed data and borrowed texture references for one lit draw.
 */
struct LitDraw {
    /**
     * @brief First material vector assigned to the UV rows.
     */
    static constexpr unsigned uv_offset_ = 11;

    /**
     * @brief Strength-weighted anisotropy direction and map presence, following the UV rows.
     */
    static constexpr unsigned anisotropy_offset_ = uv_offset_ + 2 * unsigned(TextureUvSlot::COUNT);

    /**
     * @brief Thin-film coverage, index of refraction, and thickness range in nanometers.
     */
    static constexpr unsigned iridescence_offset_ = anisotropy_offset_ + 1;

    /**
     * @brief Linear fiber reflectance and perceptual roughness.
     */
    static constexpr unsigned sheen_offset_ = iridescence_offset_ + 1;

    /**
     * @brief Rough diffuse controls and alpha-map presence, before data atlas metadata.
     */
    static constexpr unsigned diffuse_roughness_offset_ = sheen_offset_ + 1;
    static constexpr unsigned material_data_offset_     = diffuse_roughness_offset_ + 1;

    /**
     * @brief Start of the independent PBR alpha map's two UV rows.
     */
    static constexpr unsigned alpha_uv_offset_ =
        material_data_offset_ + MaterialDataLayout::row_count_;

    // These vector indices match the lit fragment layouts in GLES, Metal, and Vulkan.
    static_assert(
        diffuse_roughness_offset_ == 52 && material_data_offset_ == 53 &&
        material_data_offset_ + MaterialDataLayout::COUNT == 60 && alpha_uv_offset_ == 62);

    /**
     * @brief Material bit selecting wavelength-dependent transmission in the lit shader.
     */
    static constexpr unsigned dispersion_bit_ = 1u << 15;

    /**
     * @brief Material bits selecting a normal-only output and its flat shading option.
     */
    static constexpr unsigned normal_bit_      = 1u << 16;
    static constexpr unsigned flat_normal_bit_ = 1u << 17;

    /**
     * @brief This opaque mesh is integrated by the separate world-space emitter solver.
     */
    static constexpr unsigned world_emitter_bit_ = 1u << 18;

    /**
     * @brief Exclude the material from the current View's fog.
     */
    static constexpr unsigned no_fog_bit_ = 1u << 19;

    /**
     * @brief Select the view-space material capture and its optional baked texture.
     */
    static constexpr unsigned matcap_bit_     = 1u << 20;
    static constexpr unsigned matcap_map_bit_ = 1u << 21;

    /**
     * @brief PBR materials cannot use a matcap, so their flag selects angular bindings.
     */
    static constexpr unsigned angular_bit_ = 1u << 21;

    /**
     * @brief Angular rows follow all texture transforms. Each response owns three rows.
     */
    static constexpr unsigned angular_offset_ = alpha_uv_offset_ + 2;
    static constexpr unsigned angular_rows_   = ViewResponse::COUNT * 3;
    static_assert(angular_offset_ == 64 && angular_rows_ == 12);

    /**
     * @brief Apply the Toon ramp to direct-light irradiance.
     */
    static constexpr unsigned toon_bit_ = 1u << 22;

    /**
     * @brief Output shadow color and coverage through the shared atlas sampling path.
     */
    static constexpr unsigned shadow_material_bit_ = 1u << 23;

    /**
     * @brief Select unlit sprite color in the signed depth/output selector lane.
     */
    static constexpr float sprite_output_ = -5.0f;
    static_assert(static_cast<float>(DepthPacking::RGBA) < -sprite_output_);

    /**
     * @brief Select baked unlit color without evaluating any dynamic lights or material BRDF.
     */
    static constexpr float basic_output_ = -6.0f;

    /**
     * @brief Select the camera-centered radiance draw before any material lighting.
     */
    static constexpr float environment_background_output_ = -7.0f;

    /**
     * @brief Material uniforms in shader order, including height controls and blend coverage.
     */
    std::array<glm::vec4, angular_offset_ + angular_rows_> parameters_{};

    /**
     * @brief Borrowed extension sources and their optional packed sampler metadata.
     */
    MaterialDataLayout material_data_;

    /**
     * @brief Normal transform with the orientation sign in its bottom-right component.
     */
    Matrix normal_matrix_;

    /**
     * @brief Base, property, surface, emission, and model-specific occlusion or opacity maps.
     */
    std::array<const std::shared_ptr<const Texture>*, 5> maps_;

    /**
     * @brief Shared binding for PBR specular intensity or classic baked irradiance.
     */
    const std::shared_ptr<const Texture>* specular_or_light_map_{};

    /**
     * @brief Shared binding for specular color, Lambert environment strength, Phong AO, or Toon.
     */
    const std::shared_ptr<const Texture>* specular_color_slot_{};

    /**
     * @brief Texture for vertex displacement, borrowed from the material.
     */
    const std::shared_ptr<const Texture>& displacement_map_;

    /**
     * @brief Collect surface settings and prepare the inverse-transpose normal transform.
     * @param draw Draw that owns the source material for the lifetime of this packet.
     */
    explicit LitDraw(const Draw& draw)
        : material_data_(draw.Material().Standard()),
          displacement_map_(draw.Material().ForwardSurface().displacement_map_) {
        // MeshMaterial represents exactly one model, selected before this packet is constructed.
        const auto* standard = draw.Material().Standard();
        const auto* phong    = draw.Material().Phong();
        const auto* lambert  = draw.Material().Diffuse();
        const auto* toon     = draw.Material().Toon();
        const auto* normal   = draw.Material().Normal();
        const auto* matcap   = draw.Material().Matcap();
        const auto* shadow   = draw.Material().Shadow();
        const auto* depth    = draw.Material().Depth();
        const auto* sprite   = draw.Material().SpriteSettings();
        const auto& surface  = draw.Material().ForwardSurface();
        // Float4 packing uses the same column stride on each backend.
        const auto emission = surface.emissive_;

        /*
         * Keep existing tangent, object and height slots stable. Graph normal maps
         * have independent strength semantics and precomputed UV derivatives.
         */
        float normalSource = surface.bump_map_ ? 3.f : 0.f;
        if (surface.normal_map_) {
            switch (surface.normal_map_space_) {
            case NormalMapSpace::TANGENT:          normalSource = 1.f; break;
            case NormalMapSpace::OBJECT:           normalSource = 2.f; break;
            case NormalMapSpace::TANGENT_STRENGTH: normalSource = 4.f; break;
            case NormalMapSpace::HEIGHT_GRADIENT:  normalSource = 5.f; break;
            }
        }
        parameters_[1] = {
            emission.r_ * surface.emissive_intensity_,
            emission.g_ * surface.emissive_intensity_,
            emission.b_ * surface.emissive_intensity_,
            normalSource};
        parameters_[3] = {
            surface.normal_scale_.x_, surface.normal_scale_.y_, surface.alpha_test_, 0};
        parameters_[4] = {
            surface.bump_scale_,
            surface.displacement_scale_,
            surface.displacement_bias_,
            displacement_map_ ? 1.0f : 0.0f};
        parameters_[5] = {draw.Material().transparent_ ? 1.0f : 0.0f, 0, 0, 0};

        // Keep uniform opacity separate from coverage so it cannot move alpha cutout edges.
        parameters_[7].w = draw.Material().Opacity();
        maps_            = {
            (normal || shadow) ? nullptr : &draw.Material().map_,
            nullptr,
            surface.normal_map_ ? &surface.normal_map_ : &surface.bump_map_,
            &surface.emissive_map_,
            nullptr};
        if (standard) {
            /*
             * Reuse the geometric normal path so indexed PBR triangles
             * can retain shared vertices even when their faces are flat.
             */
            if (standard->flat_shaded_) {
                parameters_[5].w += static_cast<float>(flat_normal_bit_);
            }
            /*
             * Angular data is a uniform edit and never participates in the pipeline key.
             */
            if (standard->view_response_) {
                parameters_[5].w += static_cast<float>(angular_bit_);
                standard->view_response_->Pack(
                    std::span{parameters_}.subspan<angular_offset_, angular_rows_>());
            }
            // Square the Fresnel reflection amplitude at a dielectric's exterior surface.
            // glTF's zero IOR sentinel uses the limiting Fresnel value and refraction direction.
            const bool  legacyIor = standard->ior_ == 0.0f;
            const float ior =
                legacyIor
                    ? 1e6f
                    : std::max(
                          IsOpticalBoundary(standard->microfacet_) ? 1.e-5f : 1.0f, standard->ior_);
            const float amplitude = legacyIor ? 1.0f : 1.0f - 2.0f / (ior + 1.0f);

            /*
             * The negative standard tag carries the optical model in its magnitude.
             * The dispersion flag below still owns this lane for spectral solids.
             */
            parameters_[2] = {
                standard->roughness_,
                standard->metalness_,
                amplitude * amplitude,
                -1.f - float(standard->ForwardScattering())};
            parameters_[3].w       = std::clamp(standard->ao_map_intensity_, 0.0f, 1.0f);
            maps_[1]               = &standard->metallic_roughness_map_;
            maps_[4]               = &standard->ao_map_;
            specular_or_light_map_ = &standard->specular_intensity_map_;
            specular_color_slot_   = &standard->specular_color_map_;
            const auto tint        = standard->specular_color_;
            parameters_[9]         = {
                tint.r_,
                tint.g_,
                tint.b_,
                std::clamp(
                    standard->specular_intensity_,
                    0.0f,
                    standard->microfacet_ == MicrofacetModel::PRINCIPLED ? 2.f : 1.f)};
            parameters_[5].w += (standard->specular_intensity_map_ ? 64 : 0) +
                                (standard->specular_color_map_ ? 128 : 0);
            if (standard->clearcoat_ > 0) {
                // Cover, roughness and tangent normal gain belong to the top dielectric layer.
                parameters_[10] = {
                    standard->clearcoat_,
                    standard->clearcoat_roughness_,
                    standard->clearcoat_normal_scale_.x_,
                    standard->clearcoat_normal_scale_.y_};
                parameters_[5].w += (standard->clearcoat_map_ ? 256 : 0) +
                                    (standard->clearcoat_roughness_map_ ? 512 : 0) +
                                    (standard->clearcoat_normal_map_ ? 1024 : 0);
            }
            if (standard->ForwardAnisotropy() > 0) {
                // Bake rotation once per draw. The shader rotates and scales the map direction.
                const float strength            = std::min(standard->ForwardAnisotropy(), 1.0f);
                const float rotation            = standard->anisotropy_rotation_;
                parameters_[anisotropy_offset_] = {
                    strength * std::cos(rotation),
                    strength * std::sin(rotation),
                    strength,
                    standard->anisotropy_map_ ? 1.0f : 0.0f};
            }
            if (material_data_.FilmEnabled()) {
                parameters_[iridescence_offset_] = {
                    std::min(standard->iridescence_, 1.0f),
                    std::max(standard->iridescence_ior_, 1.0f),
                    std::max(0.0f, standard->iridescence_thickness_min_),
                    std::max(0.0f, standard->iridescence_thickness_max_)};
                parameters_[5].w += (standard->iridescence_map_ ? 2048 : 0) +
                                    (standard->iridescence_thickness_map_ ? 4096 : 0);
            }
            if (material_data_.SheenEnabled()) {
                const auto color           = standard->sheen_color_;
                parameters_[sheen_offset_] = glm::clamp(
                    glm::vec4{color.r_, color.g_, color.b_, standard->sheen_roughness_},
                    glm::vec4{0},
                    glm::vec4{1});
                parameters_[5].w += (standard->sheen_color_map_ ? 8192 : 0) +
                                    (standard->sheen_roughness_map_ ? 16384 : 0);
            }
            if (standard->diffuse_roughness_ > 0) {
                parameters_[diffuse_roughness_offset_] = {
                    standard->diffuse_roughness_,
                    standard->diffuse_roughness_map_ ? 1.0f : 0.0f,
                    0,
                    0};
            }
            if (draw.Material().Transmissive()) {
                scales_transmission_ = true;
                /*
                 * A negative reciprocal identifies a preintegrated graph
                 * transmittance. Physical materials retain distance scaling.
                 */
                const auto color = standard->attenuation_color_;
                parameters_[6]   = {
                    standard->transmission_,
                    std::max(0.0f, standard->thickness_),
                    ior,
                    standard->ForwardAttenuation()};
                parameters_[7] = {color.r_, color.g_, color.b_, parameters_[7].w};
                // Split the F-to-C separation equally around the green reference index.
                // The legacy zero-IOR limit keeps a single ray along the normal.
                const float spread =
                    legacyIor ? 0.0f : (ior - 1.0f) * 0.025f * standard->dispersion_;
                if (spread > 0 && (ior - spread < ior || ior + spread > ior)) {
                    // Preserve the negative standard-material tag while reusing its free magnitude.
                    parameters_[2].w = -spread;
                    parameters_[5].w += float(dispersion_bit_);
                }
                if (standard->transmission_map_) {
                    parameters_[5].w += 16;
                }
                if (standard->thickness_map_) {
                    parameters_[5].w += 32;
                }
            }
        } else if (phong) {
            parameters_[2] = {
                phong->specular_.r_,
                phong->specular_.g_,
                phong->specular_.b_,
                std::max(0.0001f, phong->shininess_)};
            maps_[1] = &phong->specular_map_;
            maps_[4] = &phong->alpha_map_;
            if (phong->light_map_ && phong->light_map_intensity_ != 0.0f) {
                specular_or_light_map_ = &phong->light_map_;
                parameters_[9].x       = phong->light_map_intensity_;
            }
            if (phong->ao_map_ && phong->ao_map_intensity_ != 0.0f) {
                // Keep specular, baked light, and alpha in their independent native bindings.
                specular_color_slot_ = &phong->ao_map_;
                parameters_[3].w     = phong->ao_map_intensity_;
                parameters_[5].w     = 128;
            }
            if (phong->flat_shaded_) {
                parameters_[5].w += static_cast<float>(flat_normal_bit_);
            }
        } else if (lambert) {
            // Zero selects Lambert, between negative PBR tags and positive Phong exponents.
            if (lambert->light_map_ && lambert->light_map_intensity_ != 0.0f) {
                specular_or_light_map_ = &lambert->light_map_;
                parameters_[9].x       = lambert->light_map_intensity_;
            }
            if (lambert->ao_map_intensity_ != 0.0f) {
                maps_[1]         = &lambert->ao_map_;
                parameters_[3].w = lambert->ao_map_intensity_;
            }
            maps_[4] = &lambert->alpha_map_;
            if (lambert->flat_shaded_) {
                parameters_[5].w = static_cast<float>(flat_normal_bit_);
            }
            if (toon) {
                // Reuse the inactive specular-color binding for the Toon ramp.
                specular_color_slot_ = &toon->gradient_map_;
                parameters_[5].w +=
                    static_cast<float>(toon_bit_) + (toon->gradient_map_ ? 128.0f : 0.0f);
            }
        } else if (matcap) {
            // The property unit can sample a baked sphere after the normal is evaluated.
            maps_[1]         = &matcap->matcap_;
            maps_[4]         = &matcap->alpha_map_;
            parameters_[5].w = static_cast<float>(
                matcap_bit_ | (matcap->matcap_ ? matcap_map_bit_ : 0u) |
                (matcap->flat_shaded_ ? flat_normal_bit_ : 0u));
        } else if (depth) {
            // Negative values select depth packing in the lane otherwise used for GLES shadow
            // state.
            parameters_[5].y = -static_cast<float>(depth->depth_packing_);
            maps_[4]         = &depth->alpha_map_;
        } else if (sprite) {
            parameters_[5].x = draw.Material().Transparent() ? 1.0f : 0.0f;
            parameters_[5].y = sprite_output_;
            maps_[4]         = &sprite->alpha_map_;
        } else if (shadow) {
            // Coverage comes from the shadow atlas rather than a surface texture.
            parameters_[5].w = static_cast<float>(shadow_material_bit_);
        } else if (normal) {
            // The normal shader only uses surface maps and the opacity set above.
            parameters_[5].w =
                static_cast<float>(normal_bit_ | (normal->flat_shaded_ ? flat_normal_bit_ : 0u));
        } else {
            // Basic uses the existing AO, green alpha and baked-light bindings. Keep the
            // authored tint alpha available for the shadow fragment and camera mask.
            const auto& basic = draw.Material().unlit_;
            // The optional raster coverage block can be empty on a regular blended draw.
            parameters_[3].x =
                draw.Material().RasterBlendMode() != MaterialBlendMode::NONE ? 1.0f : 0.0f;
            parameters_[3].z =
                basic.alpha_mode_ == MeshBasicOptions::AlphaMode::MASK && basic.alpha_cutoff_ > 0.0f
                    ? basic.alpha_cutoff_
                    : 0.0f;
            parameters_[3].w = basic.ao_map_intensity_;
            parameters_[5]   = {
                basic.alpha_mode_ == MeshBasicOptions::AlphaMode::OPAQUE_ALPHA ? 0.0f : 1.0f,
                basic_output_,
                0,
                basic.light_map_ ? 64.0f : 0.0f};
            parameters_[9].x       = basic.light_map_intensity_;
            maps_[1]               = basic.ao_map_intensity_ != 0.0f ? &basic.ao_map_ : nullptr;
            maps_[4]               = &draw.Material().AlphaMap();
            specular_or_light_map_ = &basic.light_map_;
        }
        if (draw.environment_background_) {
            /*
             * The visible sky has an independent orientation. Reuse the free
             * material lanes so changing it does not replace the atlas or PSO.
             */
            const auto rotation =
                EnvironmentLookup(draw.Material().unlit_.environment_.env_map_rotation_);
            const auto& atlas = draw.Material().EnvironmentAtlas();
            parameters_[5].y  = environment_background_output_;
            parameters_[9]    = {0, draw.background_filter_, rotation.z, rotation.w};
            parameters_[10]   = {
                draw.Material().color_.r_,
                rotation.x,
                rotation.y,
                draw.cube_target_ || (atlas && atlas->IsRgba16f()) ? -1.0f : 1.0f};
        } else if (const auto* environment = draw.Material().EnvironmentParameters();
                   environment && environment->env_map_ &&
                   (environment->env_map_->Atlas() || draw.cube_target_)) {
            // An explicit cube overrides scene irradiance even at zero reflectivity.
            const bool basic = parameters_[5].y == basic_output_;
            const auto cube  = MaterialCubeUniforms::Pack(draw, *environment, basic);
            parameters_[10]  = cube.controls_;
            if (environment->reflectivity_ != 0.0f) {
                /*
                 * Classic materials reuse the transmission vectors for the cube axes.
                 * Preserve the independent material opacity in the middle vector.
                 */
                parameters_[6] = cube.axis_x_;
                parameters_[7] = {glm::vec3(cube.axis_y_), parameters_[7].w};
                parameters_[8] = cube.axis_z_;
                if (lambert && lambert->specular_map_) {
                    specular_color_slot_ = &lambert->specular_map_;
                    parameters_[5].w += 128;
                }
                if (basic && draw.Material().unlit_.specular_map_) {
                    specular_color_slot_ = &draw.Material().unlit_.specular_map_;
                    parameters_[5].w += 128;
                }
            }
        }
        // Only draws that use the authored tangent axes need the vertex-stage bitangent.
        const bool coatNormal =
            standard && standard->clearcoat_ > 0 && standard->clearcoat_normal_map_;
        const bool brush = standard && standard->ForwardAnisotropy() > 0;
        parameters_[8].w =
            normalSource == 1 || normalSource == 4 || coatNormal || brush ? 1.0f : 0.0f;
        // Float-backed uniform bitmask. Its bits skip the corresponding white fallback fetch.
        parameters_[5].w += (Map(0) ? 1 : 0) + (!matcap && Map(1) ? 2 : 0) + (Map(3) ? 4 : 0) +
                            (Map(4) && (!standard || parameters_[3].w > 0) ? 8 : 0);
        if (draw.world_emitter_) {
            parameters_[5].w += static_cast<float>(world_emitter_bit_);
        }
        if (!draw.Material().fog_) {
            parameters_[5].w += static_cast<float>(no_fog_bit_);
        }
        if (draw.Wireframe()) {
            // A rasterized edge has no polygon derivatives for a flat face normal.
            parameters_[5].w = static_cast<float>(unsigned(parameters_[5].w) & ~flat_normal_bit_);
        }

        // Keep each map's UV routing independent even when it aliases another slot's pixels.
        const bool secondaryUvs = !draw.geometry_->SecondaryUvs().empty();
        const auto set = [&](TextureUvSlot slot, const std::shared_ptr<const Texture>& map) {
            const auto rows        = PackTextureUv(map, secondaryUvs);
            const auto first       = uv_offset_ + 2 * unsigned(slot);
            parameters_[first]     = rows[0];
            parameters_[first + 1] = rows[1];
        };
        set(TextureUvSlot::BASE, Map(0));
        if (!matcap) {
            // Matcap samples view-space coordinates and does not need a geometry UV transform.
            set(TextureUvSlot::PROPERTY, Map(1));
        }
        set(TextureUvSlot::SURFACE, Map(2));
        set(TextureUvSlot::EMISSIVE, Map(3));
        set(TextureUvSlot::OCCLUSION, Map(4));
        set(TextureUvSlot::DISPLACEMENT, displacement_map_);
        set(TextureUvSlot::SPECULAR_INTENSITY, SpecularOrLightMap());
        if (specular_color_slot_ && !toon) {
            // The ramp address comes from normal/light alignment instead of mesh UVs.
            set(TextureUvSlot::SPECULAR_COLOR, *specular_color_slot_);
        }
        if (standard) {
            set(TextureUvSlot::TRANSMISSION, standard->transmission_map_);
            set(TextureUvSlot::THICKNESS, standard->thickness_map_);
            set(TextureUvSlot::CLEARCOAT, standard->clearcoat_map_);
            set(TextureUvSlot::CLEARCOAT_ROUGHNESS, standard->clearcoat_roughness_map_);
            set(TextureUvSlot::CLEARCOAT_NORMAL, standard->clearcoat_normal_map_);
            if (material_data_.Source(MaterialDataLayout::ANISOTROPY)) {
                set(TextureUvSlot::ANISOTROPY, standard->anisotropy_map_);
            }
            if (material_data_.Source(MaterialDataLayout::FILM)) {
                set(TextureUvSlot::IRIDESCENCE, standard->iridescence_map_);
            }
            if (material_data_.Source(MaterialDataLayout::FILM_THICKNESS)) {
                set(TextureUvSlot::IRIDESCENCE_THICKNESS, standard->iridescence_thickness_map_);
            }
            if (material_data_.Source(MaterialDataLayout::SHEEN_COLOR)) {
                set(TextureUvSlot::SHEEN_COLOR, standard->sheen_color_map_);
            }
            if (material_data_.Source(MaterialDataLayout::SHEEN_ROUGHNESS)) {
                set(TextureUvSlot::SHEEN_ROUGHNESS, standard->sheen_roughness_map_);
            }
            if (material_data_.Source(MaterialDataLayout::DIFFUSE_ROUGHNESS)) {
                set(TextureUvSlot::DIFFUSE_ROUGHNESS, standard->diffuse_roughness_map_);
            }
            if (standard->alpha_map_) {
                // Give coverage and AO independent coordinates without consuming a new sampler.
                const auto rows               = PackTextureUv(standard->alpha_map_, secondaryUvs);
                parameters_[alpha_uv_offset_] = rows[0];
                parameters_[alpha_uv_offset_ + 1]        = rows[1];
                parameters_[diffuse_roughness_offset_].z = 1;
            }
        }
        const auto& rows = material_data_.Rows();
        std::ranges::copy(rows, parameters_.begin() + material_data_offset_);
        /*
         * Only the base transform carries stream flags. Other affine UV
         * transforms use XYZ of their second row. Reuse the four free
         * components and the next free lane for color binding so the vertex layout and resource
         * bindings stay fixed.
         */
        if (standard) {
            const auto basis               = GeneratedFrame(draw);
            parameters_[uv_offset_ + 3].w  = basis.x;
            parameters_[uv_offset_ + 5].w  = basis.y;
            parameters_[uv_offset_ + 7].w  = basis.z;
            parameters_[uv_offset_ + 9].w  = basis.w;
            parameters_[uv_offset_ + 11].w = float(draw.color_binding_);
        }
        output_mode_   = parameters_[5].y;
        base_uv_flags_ = parameters_[uv_offset_ + 1].w;
        UpdatePlacement(draw, true);
    }

    /**
     * @brief Let the native instance tint supply RGB while retaining the material's alpha.
     */
    void UseInstanceTint() noexcept {
        parameters_[0] = {1, 1, 1, parameters_[0].w};
    }

    /**
     * @brief Set the GLES shadow-reception lane when the current output mode supports it.
     * @param receives Whether this draw samples the View's shadow atlas.
     */
    void SetShadowReception(bool receives) noexcept {
        if (output_mode_ == 0) {
            parameters_[5].y = receives ? 1.0f : 0.0f;
        }
    }

    /**
     * @brief Set the Metal pass's auxiliary surface lanes before binding its uniforms.
     * @param emissive Whether screen-space lighting treats this placement as an emitter.
     * @param attributes Presence of secondary UVs and vertex colors in the bound streams.
     */
    void SetAuxiliarySurface(bool emissive, float attributes) noexcept {
        parameters_[5].z              = emissive ? 1.0f : 0.0f;
        parameters_[uv_offset_ + 1].w = attributes;
    }

    /**
     * @brief Borrow a bound map or an empty texture handle for a white fallback.
     * @param slot Texture unit in shader order.
     * @return Texture ownership token consumed by the backend texture cache.
     */
    [[nodiscard]] const std::shared_ptr<const Texture>& Map(std::size_t slot) const noexcept {
        static const std::shared_ptr<const Texture> white;
        return maps_[slot] ? *maps_[slot] : white;
    }

    /**
     * @brief Borrow the model's texture occupying the shared specular or baked-light slot.
     * @return The authored texture or an empty handle for the backend's white fallback.
     */
    [[nodiscard]] const std::shared_ptr<const Texture>& SpecularOrLightMap() const noexcept {
        static const std::shared_ptr<const Texture> empty;
        return specular_or_light_map_ ? *specular_or_light_map_ : empty;
    }

    /**
     * @brief Borrow the model's texture occupying the shared specular color slot.
     * @return The authored texture or an empty handle for the backend's white fallback.
     */
    [[nodiscard]] const std::shared_ptr<const Texture>& SpecularColorSlot() const noexcept {
        static const std::shared_ptr<const Texture> empty;
        return specular_color_slot_ ? *specular_color_slot_ : empty;
    }

private:

    friend class LitDrawCache;

    /**
     * @brief Refresh draw-local rows after validating material and geometry reuse.
     * @param draw Placement sharing the packed material and geometry variant.
     * @param basisChanged True when the model's scale, orientation or shear changed.
     */
    void UpdatePlacement(const Draw& draw, bool basisChanged) noexcept {
        const auto color = draw.MaterialColor();
        parameters_[0]   = {color.r_, color.g_, color.b_, color.a_};
        // Previous native commands may have supplied pass-local overrides in these lanes.
        parameters_[5].y              = output_mode_;
        parameters_[5].z              = 0.0f;
        parameters_[uv_offset_ + 1].w = base_uv_flags_;
        if (basisChanged) {
            // Nonuniform scaling needs a new inverse transpose and the local thickness scale.
            normal_matrix_ = RasterNormalMatrix(draw.model_);
            if (scales_transmission_) {
                const glm::mat3 basis{draw.model_};
                parameters_[8].x = glm::length(basis[0]);
                parameters_[8].y = glm::length(basis[1]);
                parameters_[8].z = glm::length(basis[2]);
            }
        }
    }

    /**
     * @brief Original output selector before adding the GLES shadow reception flag.
     */
    float output_mode_{};

    /**
     * @brief Original UV lane before Metal binds its vertex attribute presence flags.
     */
    float base_uv_flags_{};

    /**
     * @brief Whether material row eight contains the model-dependent PBR thickness scale.
     */
    bool scales_transmission_{};
};

}  // namespace XOS::Nerion::Detail
#endif
