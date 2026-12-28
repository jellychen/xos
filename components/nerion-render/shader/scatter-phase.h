/**
 * @file scatter-phase.h
 * @brief Named phase functions with linkable volume scattering parameters.
 */

#ifndef NXR_RENDER_SHADER_SCATTER_PHASE_H
#define NXR_RENDER_SHADER_SCATTER_PHASE_H

#include "shader-input.h"

#include <string_view>
#include <utility>

namespace XOS::Nerion {

/**
 * @brief Choose the angular distribution of a Volume Scatter node.
 * @details Arguments are scalar expressions evaluated once for each graph publication.
 */
class ScatterPhase final {
    friend class ShaderGraph;

public:

    /**
     * @brief Bias scattering along the incoming direction.
     * @param anisotropy Signed mean cosine in the interval [-1, 1].
     * @return Henyey-Greenstein distribution.
     */
    [[nodiscard]] static ScatterPhase HenyeyGreenstein(ShaderInput anisotropy = 0.f) {
        return {"HENYEY_GREENSTEIN", "anisotropy", std::move(anisotropy)};
    }

    /**
     * @brief Select the symmetric molecular scattering distribution.
     * @return Rayleigh phase.
     */
    [[nodiscard]] static ScatterPhase Rayleigh() {
        return {"RAYLEIGH"};
    }

    /**
     * @brief Shape the forward and backward peaks using an angular correction.
     * @param anisotropy Henyey-Greenstein parameter before correction.
     * @param alpha Nonnegative coefficient of the squared scattering cosine.
     * @return Draine phase.
     */
    [[nodiscard]] static ScatterPhase Draine(
        ShaderInput anisotropy = 0.f,
        ShaderInput alpha      = 0.5f) {
        return {"DRAINE", "anisotropy", std::move(anisotropy), "alpha", std::move(alpha)};
    }

    /**
     * @brief Approximate the scattering of spherical water droplets.
     * @param diameter Droplet diameter in micrometers.
     * @return Mie phase fitted to the supplied particle size.
     */
    [[nodiscard]] static ScatterPhase Mie(ShaderInput diameter = 20.f) {
        return {"MIE", "diameter", std::move(diameter)};
    }

    /**
     * @brief Describe particles suspended in a liquid.
     * @param ior Relative index of refraction of the particles.
     * @param backscatter Fraction of light scattered into the backward hemisphere.
     * @return Fournier-Forand distribution.
     */
    [[nodiscard]] static ScatterPhase FournierForand(
        ShaderInput ior         = 1.33f,
        ShaderInput backscatter = 0.1f) {
        return {"FOURNIER_FORAND", "ior", std::move(ior), "backscatter", std::move(backscatter)};
    }

private:

    /**
     * @brief Bind only the sockets that belong to the requested phase.
     * @param type Catalog identifier.
     * @param first First optional socket name.
     * @param a First scalar input.
     * @param second Second optional socket name.
     * @param b Second scalar input.
     */
    ScatterPhase(
        std::string_view type,
        std::string_view first  = {},
        ShaderInput      a      = 0.f,
        std::string_view second = {},
        ShaderInput      b      = 0.f)
        : type_(type), first_(first), second_(second), a_(std::move(a)), b_(std::move(b)) {
    }

    /**
     * @brief String literals supplied exclusively by the named factories.
     */
    std::string_view type_, first_, second_;

    /**
     * @brief Scalar literals or links to graph-local producers.
     */
    ShaderInput a_, b_;
};

}

#endif
