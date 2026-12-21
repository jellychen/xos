/**
 * @file tensor-budget.h
 * @brief Computes the homogeneous tolerance for tensor knot and degree edits.
 * @details C++20 adaptation of NVIDIA USD BRep v1.0.1 SMLib. See solid/NOTICE.
 */

#ifndef TS_SOLID_NURBS_TENSOR_BUDGET_H
#define TS_SOLID_NURBS_TENSOR_BUDGET_H

#include "solid/surface/tensor.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace XOS::TS::Solid::Detail {

/**
 * @brief Converts model tolerance to the native homogeneous budget.
 * @param net Original surface controls.
 * @param polynomial Whether weights are omitted.
 * @param tolerance User budget in model units.
 * @return Scaled budget using N_SrfMinMaxWeightPosVectors.
 */
inline double TensorBudget(const Tensor& net, bool polynomial, double tolerance) noexcept {
    if (polynomial) {
        return tolerance;
    }
    double weight = std::numeric_limits<double>::max(), squared = 0.;
    for (const auto& h : net.controls_) {
        const auto p = glm::dvec3(h) * (1. / h.w);
        weight       = std::min(weight, h.w);
        squared      = std::max(squared, p.x * p.x + p.y * p.y + p.z * p.z);
    }
    return (tolerance * weight) / (1. + std::sqrt(squared));
}

}

#endif
