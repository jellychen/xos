/**
 * @file curvature-corner.cc
 * @brief Builds the stopped quintic roll without the untrimmed axial extensions.
 * @details C++20 adaptation of NVIDIA SMLib and SolidCore blend geometry. See solid/NOTICE.
 */

#include "curvature-corner.h"
#include "curvature-section.h"
#include "solid/surface/tensor.h"

namespace XOS::TS::Solid {

namespace Detail {

/**
 * @brief Builds the quintic normal section of a stopped round and its axial cubic sweep.
 * @param foot Intersection of the original supports in the setback plane.
 * @param first Vector from the corner to the first rail.
 * @param last Vector from the corner to the second rail.
 * @param step Surviving directed length of the straight edge.
 * @return Normal section in U, axial travel in V, or an invalid surface on failure.
 */
Surface CurvatureWall(glm::dvec3 foot, glm::dvec3 first, glm::dvec3 last, glm::dvec3 step) {
    const auto profile = FairQuintic(foot + first, foot + last, foot);
    if (!profile) {
        return {};
    }

    Tensor net{
        {*Basis::Uniform(5), *Basis::Uniform(3)},
        {}
    };
    net.controls_.reserve(24);
    for (unsigned i = 0; i <= 3; ++i) {
        const glm::dvec4 shift(step * (double(i) / 3.), 0.);
        for (const auto& p : *profile) {
            net.controls_.push_back(p + shift);
        }
    }
    return Surface::Nurbs(std::move(net));
}

}

}
