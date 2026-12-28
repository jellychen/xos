/**
 * @file translation-net.h
 * @brief Forms a tensor from positive homogeneous section and displacement curves.
 */

#ifndef TS_SOLID_SURFACE_TRANSLATION_NET_H
#define TS_SOLID_SURFACE_TRANSLATION_NET_H

#include "surface.h"

namespace XOS::TS::Solid::Detail {

/**
 * @brief Forms the rational sum in U-fast order without transposing the completed tensor.
 * @param u Section knots.
 * @param section Section controls in homogeneous coordinates.
 * @param v Trajectory knots.
 * @param trajectory Trajectory controls in homogeneous coordinates.
 * @param origin Offset subtracted from trajectory points before addition.
 * @return Owned tensor or no value for invalid weights, excess dimensions or cancellation.
 */
[[nodiscard]] std::optional<Tensor> TranslationNet(
    const Basis&                u,
    std::span<const glm::dvec4> section,
    const Basis&                v,
    std::span<const glm::dvec4> trajectory,
    glm::dvec3                  origin = {});

}

#endif
