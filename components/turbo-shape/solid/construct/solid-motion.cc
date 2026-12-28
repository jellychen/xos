/**
 * @file solid-motion.cc
 * @brief Validates rigid motions before constructing a solid envelope.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "solid-motion.h"
#include "motion-envelope.h"

#include <cmath>
#include <numbers>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid {

/**
 * @brief Resolves symmetry before choosing a moving boundary construction.
 * @param body Stationary source.
 * @param motion Requested displacement.
 * @return Complete envelope or an empty result.
 */
Body SweptVolume(const Body& body, const SolidMotion& motion) {
    if (!body) {
        return {};
    }
    const auto round = Detail::ReadCompleteRoundProfile(body);
    if (motion.slide_) {
        const auto length = glm::length(motion.by_);
        if (!(length > 0. && std::isfinite(length))) {
            return {};
        }
        return round ? Detail::SlideRound(*round, motion.by_)
                     : Detail::SlidePlanes(body, motion.by_);
    }

    constexpr double kTau   = 2. * std::numbers::pi;
    auto             axis   = motion.axis_;
    const auto       length = glm::length(axis.direction_);
    const auto       angle = motion.angle_, rise = motion.rise_;
    if (!(length > 0. && std::isfinite(length) && std::isfinite(glm::length(axis.origin_)) &&
          angle > 0. && angle <= 100. * kTau && std::isfinite(rise)) ||
        (!rise && angle >= kTau)) {
        return {};
    }
    axis.direction_ /= length;
    if (round) {
        const auto& wall = *round->outer_;
        if (glm::length(glm::cross(axis.direction_, wall.z_)) > 1.e-14) {
            return {};
        }
        /*
         * For a coaxial screw the rotated tool is invariant at every instant.
         * Only the axial interval increases, even with a negative lead.
         */
        if (glm::length(glm::cross(wall.origin_ - axis.origin_, wall.z_)) <=
            1.e-14 * wall.radius_) {
            return rise ? Detail::SlideRound(*round, rise * axis.direction_) : body;
        }
        return rise ? Body{} : Detail::TurnRound(*round, axis, angle);
    }
    return rise ? Body{} : Detail::TurnPrism(body, axis, angle);
}

}
