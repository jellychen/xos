/**
 * @file skin-separation.h
 * @brief Checks adjacent tensor walls using their common section parameter.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_TOPO_SKIN_SEPARATION_H
#define TS_SOLID_TOPO_SKIN_SEPARATION_H

#include "boundary.h"
#include "solid/surface/tensor.h"

namespace XOS::TS::Solid::Detail {

/**
 * @brief Recognizes a regular wall formed by quarter ellipses to a common pole.
 * @param net Clamped positive tensor chart.
 * @param epsilon Geometric resolution.
 * @param axes Receives the projected chord, lift direction and transverse direction.
 * @return True if every internal height is a positive scaling of a simple base.
 */
[[nodiscard]] bool DomeAxes(const Tensor& net, double epsilon, std::array<glm::dvec3, 3>& axes);

/**
 * @brief Proves one-sidedness on either side of an interpolated longitudinal seam.
 * @param shell Closed incidence with native isoparametric boundaries.
 * @param first First face.
 * @param second Second face.
 * @param epsilon Model-scale resolution.
 * @param work Remaining control comparisons.
 * @return True only for certified neighbours meeting on their common boundary.
 */
[[nodiscard]] bool SeparateSkin(
    const Boundary& shell,
    unsigned        first,
    unsigned        second,
    double          epsilon,
    std::size_t&    work);

/**
 * @brief Uses a common projected tangent cone only for a certified, complete seam.
 * @param shell Closed oriented topology and checked spatial edge maps.
 * @param first First tensor or planar face.
 * @param second Its neighbor across one full isoparametric boundary.
 * @param epsilon Model-space resolution.
 * @param work Remaining comparison budget.
 * @return True when only the bound seam can be shared.
 */
[[nodiscard]] bool SeparateSeam(
    const Boundary& shell,
    unsigned        first,
    unsigned        second,
    double          epsilon,
    std::size_t&    work);

}

#endif
