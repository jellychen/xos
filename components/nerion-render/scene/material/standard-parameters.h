/**
 * @file standard-parameters.h
 * @brief Controls for the metallic-roughness shading model.
 */

#ifndef NXR_RENDER_SCENE_MATERIAL_STANDARD_PARAMETERS_H
#define NXR_RENDER_SCENE_MATERIAL_STANDARD_PARAMETERS_H

#include "lit-parameters.h"
#include "microfacet-model.h"
#include "../../svm/view-response.h"

#include <glm/vec3.hpp>

#include <limits>
#include <memory>

namespace XOS::Nerion::Detail {
struct ClosureSet;
struct Conductor;
struct RayPortal;
struct VolumeDistribution;
}

namespace XOS::Nerion {

/**
 * @brief Set GGX reflectance, surface roughness and ambient occlusion on a standard material.
 */
struct MeshStandardParameters : MeshLitParameters {
    /**
     * @brief Metal fraction in [0, 1]. Multiply by the packed map's blue channel.
     */
    float metalness_{};

    /**
     * @brief Shared angular signals evaluated at each ray hit or raster fragment.
     */
    std::shared_ptr<const Detail::ViewResponse> view_response_;

    /**
     * @brief Independent graph lobes, absent for a single native surface.
     * @details A published set owns its leaves and never refers to the authoring pool.
     */
    std::shared_ptr<const Detail::ClosureSet> closures_;

    /**
     * @brief Perceptual roughness in [0, 1]. Multiply by the packed map's green channel.
     */
    float roughness_{1};

    /**
     * @brief Dielectric refractive index. The default of 1.5 gives 4% normal incidence reflectance.
     * A value of zero selects the glTF legacy specular-glossiness convention.
     */
    float ior_{1.5f};

    /**
     * @brief Apply the authored glass color to both reflection and refraction at each interface.
     * @details A standard transmitting solid instead distributes its tint over entry and exit.
     */
    bool tint_interface_{};

    /**
     * @brief Scattering law retained when the graph is flattened to a standard surface.
     */
    MicrofacetModel microfacet_{MicrofacetModel::STANDARD};

    /**
     * @brief Optional complex refractive index for the metallic reflection lobe.
     */
    std::shared_ptr<const Detail::Conductor> conductor_;

    /**
     * @brief Optional world-space destination of a Ray Portal BSDF.
     */
    std::shared_ptr<const Detail::RayPortal> ray_portal_;

    /**
     * @brief Recover the directional energy lost by the first GGX scattering event.
     */
    bool multiple_scattering_{true};

    /**
     * @brief Select the UV-oriented anisotropy used by the standard forward shader.
     * @details Graph BSDFs keep their path-only anisotropy separate. The
     * deferred reflection closure uses a single scalar width.
     * @return Strength for imported materials, zero for graph closures.
     */
    [[nodiscard]] float ForwardAnisotropy() const noexcept {
        return microfacet_ == MicrofacetModel::STANDARD ? anisotropy_ : 0.f;
    }

    /**
     * @brief Encode the graph response for the real-time material record.
     * @return Zero for imported materials, four for Lambert, eight for translucent, nine for
     * refraction, thirteen for holdout, otherwise the lobe code with bit two for single scattering.
     */
    [[nodiscard]] unsigned ForwardScattering() const noexcept {
        /*
         * The viewport uses diffuse shading for cloth and angular cones, and GGX for refraction.
         */
        if (IsSheen(microfacet_) || IsToon(microfacet_)) {
            return static_cast<unsigned>(MicrofacetModel::DIFFUSE);
        }
        /*
         * Both single-scatter glass distributions use the same real-time fit.
         */
        if (IsGlass(microfacet_)) {
            return microfacet_ == MicrofacetModel::GLASS && multiple_scattering_ ? 3u : 7u;
        }
        if (IsRefraction(microfacet_)) {
            return static_cast<unsigned>(MicrofacetModel::REFRACTION_GGX);
        }
        if (microfacet_ == MicrofacetModel::STANDARD || microfacet_ == MicrofacetModel::DIFFUSE ||
            microfacet_ == MicrofacetModel::TRANSLUCENT ||
            microfacet_ == MicrofacetModel::HOLDOUT || microfacet_ == MicrofacetModel::RAY_PORTAL) {
            return static_cast<unsigned>(microfacet_);
        }
        /*
         * Retain the layered forward evaluator for lobes that require a second
         * frame or wavelength-dependent Fresnel terms.
         */
        if (iridescence_ > 0 || clearcoat_ > 0 || dispersion_ > 0 || sheen_color_.r_ > 0 ||
            sheen_color_.g_ > 0 || sheen_color_.b_ > 0) {
            return 0;
        }
        return static_cast<unsigned>(microfacet_) | (multiple_scattering_ ? 0u : 4u);
    }

    /**
     * @brief Dielectric scale in [0, 1] for glTF or [0, 2] for the graph IOR level.
     */
    float specular_intensity_{1};

    /**
     * @brief Linear RGB multiplier for dielectric reflectance at normal incidence.
     */
    Color specular_color_{1, 1, 1, 1};

    /**
     * @brief Optional intensity map sampled from its linear alpha channel.
     */
    std::shared_ptr<const Texture> specular_intensity_map_;

    /**
     * @brief Optional color map sampled from its RGB channels after sRGB decoding.
     */
    std::shared_ptr<const Texture> specular_color_map_;

    /**
     * @brief Coverage of a dielectric clearcoat with IOR 1.5. Zero disables the layer.
     */
    float clearcoat_{};

    /**
     * @brief Perceptual roughness of the clearcoat lobe, independent of substrate roughness.
     */
    float clearcoat_roughness_{};

    /**
     * @brief Optional linear red channel multiplier for clearcoat coverage.
     */
    std::shared_ptr<const Texture> clearcoat_map_;

    /**
     * @brief Optional linear green channel multiplier for clearcoat roughness.
     */
    std::shared_ptr<const Texture> clearcoat_roughness_map_;

    /**
     * @brief Optional linear tangent-space RGB normal map for the clearcoat layer.
     */
    std::shared_ptr<const Texture> clearcoat_normal_map_;

    /**
     * @brief XY multipliers for the clearcoat normal map, applied before normalization.
     */
    Vec2 clearcoat_normal_scale_{1, 1};

    /**
     * @brief Strength of tangent-oriented GGX reflections, from zero to one.
     * @details Use a positive value for brushed metal or other directional surfaces.
     */
    float anisotropy_{};

    /**
     * @brief Counterclockwise rotation in radians from the tangent to the bitangent.
     * @details Applies to the uniform direction or to every sampled direction in the map.
     */
    float anisotropy_rotation_{};

    /**
     * @brief Optional linear RG tangent-space direction and blue strength multiplier.
     * @details Set a positive anisotropy and assign the map with its own UV channel and transform.
     */
    std::shared_ptr<const Texture> anisotropy_map_;

    /**
     * @brief Coverage of the interfering thin film from zero to one. Zero skips the film.
     */
    float iridescence_{};

    /**
     * @brief Index of refraction of the film, independent of the substrate's index.
     */
    float iridescence_ior_{1.3f};

    /**
     * @brief Thickness in nanometers at a green thickness-map value of zero.
     */
    float iridescence_thickness_min_{100.0f};

    /**
     * @brief Thickness in nanometers at green one, or the constant thickness without a map.
     */
    float iridescence_thickness_max_{400.0f};

    /**
     * @brief Optional linear red channel multiplier for thin-film coverage.
     */
    std::shared_ptr<const Texture> iridescence_map_;

    /**
     * @brief Optional linear green channel selecting a thickness within the configured range.
     */
    std::shared_ptr<const Texture> iridescence_thickness_map_;

    /**
     * @brief Linear RGB reflectance of the fibers. Use zero RGB to disable the sheen layer.
     */
    Color sheen_color_{0, 0, 0, 1};

    /**
     * @brief Perceptual roughness of the fiber lobe, independent of the underlying surface.
     */
    float sheen_roughness_{};

    /**
     * @brief Optional sRGB color map multiplied by the linear sheen color after decoding.
     */
    std::shared_ptr<const Texture> sheen_color_map_;

    /**
     * @brief Optional linear alpha channel multiplier for sheen roughness.
     */
    std::shared_ptr<const Texture> sheen_roughness_map_;

    /**
     * @brief Perceptual roughness of the diffuse lobe, independent of specular roughness.
     * @details Zero selects Lambert. Use values in [0, 1] for energy-preserving rough diffuse.
     */
    float diffuse_roughness_{};

    /**
     * @brief Optional linear red-channel multiplier for diffuse roughness.
     */
    std::shared_ptr<const Texture> diffuse_roughness_map_;

    /**
     * @brief Specular transmission fraction in [0, 1], independent of Alpha coverage.
     */
    float transmission_{};

    /**
     * @brief Optional linear transmission texture, sampled from its red channel.
     */
    std::shared_ptr<const Texture> transmission_map_;

    /**
     * @brief Optical dispersion expressed as 20 divided by the Abbe number.
     * @details Zero uses one transmission ray. Positive values separate the red, green and
     * blue exit rays around the material IOR. Values above one exaggerate the effect.
     */
    float dispersion_{};

    /**
     * @brief Uniform linear RGB absorption per world unit from the graph's volume terminal.
     */
    glm::vec3 volume_absorption_{};

    /**
     * @brief Uniform linear RGB out-scattering coefficients per world unit.
     */
    glm::vec3 volume_scattering_{};

    /**
     * @brief Linear radiance emitted per world unit inside a homogeneous volume.
     */
    glm::vec3 volume_emission_{};

    /**
     * @brief Henyey-Greenstein mean cosine, kept away from the two singularities.
     */
    float volume_anisotropy_{};

    /**
     * @brief Immutable angular lobes for distributions beyond one Henyey-Greenstein term.
     */
    std::shared_ptr<const Detail::VolumeDistribution> volume_distribution_;

    /**
     * @brief Real-time phase after applying the material graph's closure weights.
     */
    float forward_volume_anisotropy_{};

    /**
     * @brief Keep the scattering program stable when an edit crosses zero density.
     */
    bool has_volume_scatter_{};

    /**
     * @brief Mark an invisible medium boundary with no surface scattering event.
     */
    bool volume_only_{};

    /**
     * @brief Retain a connected volume across edits through zero density.
     */
    bool has_volume_{};

    /**
     * @brief Whether a forward placement already integrated the medium into attenuation_color_.
     */
    bool volume_filter_{};

    /**
     * @brief Pack one integrated graph tint or a distance-scaled physical attenuation.
     * @return Negative one for a graph filter, zero for no absorption or inverse distance.
     */
    [[nodiscard]] float ForwardAttenuation() const noexcept {
        if (volume_filter_) {
            return -1.f;
        }
        return attenuation_distance_ > 0.f ? 1.f / attenuation_distance_ : 0.f;
    }

    /**
     * @brief Volume thickness in mesh-local units. Use zero for a thin surface.
     */
    float thickness_{};

    /**
     * @brief Optional linear thickness texture, sampled from its green channel.
     */
    std::shared_ptr<const Texture> thickness_map_;

    /**
     * @brief Distance in world space at which light takes on the attenuation color.
     */
    float attenuation_distance_{std::numeric_limits<float>::infinity()};

    /**
     * @brief Linear RGB transmittance at the attenuation distance.
     */
    Color attenuation_color_{1, 1, 1, 1};

    /**
     * @brief Optional linear glTF metallic-roughness texture, packed as G roughness and B
     * metalness.
     */
    std::shared_ptr<const Texture> metallic_roughness_map_;

    /**
     * @brief Green-channel opacity map with independent UVs and sampling.
     * @details Multiplies base color alpha before alpha testing, hashing, and blending. Assign
     * a linear texture and set transparent_ when it supplies fractional coverage.
     */
    std::shared_ptr<const Texture> alpha_map_;

    /**
     * @brief Optional linear ambient occlusion texture, sampled from the red channel.
     */
    std::shared_ptr<const Texture> ao_map_;

    /**
     * @brief Amount of red-channel occlusion applied to indirect light, in [0, 1].
     */
    float ao_map_intensity_{1};

    /**
     * @brief Use triangle normals reconstructed after skinning and morphing.
     * @details Enable for faceted meshes without a vertex normal stream.
     */
    bool flat_shaded_{};
};

}  // namespace XOS::Nerion
#endif
