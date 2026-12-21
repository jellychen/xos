/**
 * @file conductor.h
 * @brief RGB optical constants for a conductor seen from air.
 */

#ifndef NXR_NERION_RENDER_SVM_CONDUCTOR_H
#define NXR_NERION_RENDER_SVM_CONDUCTOR_H

#include <glm/glm.hpp>

namespace XOS::Nerion::Detail {

/**
 * @brief Keep the physical Fresnel data in the immutable material snapshot.
 */
struct Conductor {
    /**
     * @brief Real part of the relative refractive index.
     */
    glm::vec3 ior_;

    /**
     * @brief Imaginary part of the relative refractive index.
     */
    glm::vec3 extinction_;

    /**
     * @brief Mean reflectance for the multiple-scattering energy correction.
     */
    glm::vec3 average_;

    /**
     * @brief Evaluate the unpolarized conductor Fresnel term at the microfacet.
     * @param cosine Absolute cosine of incidence relative to the half-vector.
     * @return Mean of the two polarized power reflection coefficients.
     */
    [[nodiscard]] glm::vec3 Reflectance(float cosine) const noexcept {
        /*
         * The transmitted wave vector is complex. Only its magnitude squared
         * and real part are needed for the perpendicular and parallel powers.
         */
        const float square        = cosine * cosine;
        const float sine2         = 1.f - square;
        const auto  real          = ior_ * ior_ - extinction_ * extinction_ - sine2;
        const auto  imag          = 2.f * ior_ * extinction_;
        const auto  norm          = glm::sqrt(real * real + imag * imag);
        const auto  twice         = 2.f * cosine * glm::sqrt(glm::max(0.5f * (norm + real), 0.f));
        const auto  sum           = norm + square;
        const auto  weighted      = square * norm + sine2 * sine2;
        const auto  perpendicular = (sum - twice) / glm::max(sum + twice, 1.e-30f);
        const auto ratio = (weighted - sine2 * twice) / glm::max(weighted + sine2 * twice, 1.e-30f);
        return 0.5f * perpendicular * (1.f + ratio);
    }

    /**
     * @brief Evaluate the forward renderer's two-angle conductor approximation.
     * @param cosine Cosine of incidence for the lookup table endpoint.
     * @return RGB reflectance at that endpoint.
     */
    [[nodiscard]] glm::vec3 Forward(float cosine) const noexcept {
        const auto norm          = ior_ * ior_ + extinction_ * extinction_;
        const auto cross         = 2.f * cosine * ior_;
        const auto parallel      = norm * (cosine * cosine) + 1.f;
        const auto perpendicular = norm + cosine * cosine;
        return 0.5f * ((parallel - cross) / (parallel + cross) +
                       (perpendicular - cross) / (perpendicular + cross));
    }

    /**
     * @brief Fit the hemispherical integral once when publishing an edited graph.
     * @param index Real refractive indices in RGB order.
     * @param extinction Imaginary refractive indices in RGB order.
     */
    Conductor(glm::vec3 index, glm::vec3 extinction)
        : ior_(glm::max(index, 0.f)), extinction_(glm::max(extinction, 0.f)) {
        constexpr float u     = 6.f / 7.f;
        constexpr float fifth = u * u * u * u * u;
        const auto      face  = Forward(1.f);
        const auto      edge  = Reflectance(1.f / 7.f);
        const auto      b     = (glm::mix(face, glm::vec3{1}, fifth) - edge) * (7.f / (u * fifth));
        average_              = glm::clamp(face + (1.f - face) / 21.f - b / 126.f, 0.f, 1.f);
    }
};

}

#endif
