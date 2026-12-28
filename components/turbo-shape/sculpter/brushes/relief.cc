/**
 * @file relief.cc
 * @brief Evaluates buildup, incision and plane-based brush profiles.
 */

#include "kernel.h"

#include <algorithm>
#include <cmath>

namespace XOS::TS::Sculpter::Detail {

/**
 * @brief Evaluates relief relative to the common fitted plane.
 * @param input Measurements in the unreflected brush frame.
 * @return Model-space displacement of one vertex.
 */
glm::dvec3 Relief(const Input& input) noexcept {
    const auto tangent = input.offset_ - input.normal_ * glm::dot(input.offset_, input.normal_);
    switch (input.tool_) {
    case Tool::DRAW:         return Draw(input);
    case Tool::DRAW_SHARP:   return -Draw(input);
    case Tool::INFLATE:      return Inflate(input);
    case Tool::BLOB:         return Draw(input) + 0.25 * input.pinch_ * tangent;
    case Tool::CREASE:
    case Tool::CREASE_SHARP: return Crease(input);
    case Tool::PINCH:        return Pinch(input);
    case Tool::SMOOTH:       return Smooth(input);
    case Tool::LAYER:        {
        /*
         * Cap buildup against the stroke baseline to avoid a new layer at every event.
         */
        const double limit  = 0.105 * input.radius_;
        const double target = std::copysign(limit, input.strength_);
        return input.vertex_normal_ *
               ((target - input.accumulated_) * std::abs(input.strength_) * input.falloff_);
    }
    case Tool::CLAY:        return Clay(input);
    case Tool::CLAY_STRIPS: {
        const double depth =
            0.15 - std::copysign(1.0, input.strength_) * input.height_ / input.radius_;
        const double weight = std::max(0.0, depth * (1.0 - depth));
        return input.normal_ * (weight * input.radius_ * input.strength_);
    }
    case Tool::CLAY_THUMB: {
        const auto   along  = input.drag_ - input.normal_ * glm::dot(input.drag_, input.normal_);
        const double travel = glm::length(along);
        if (travel <= input.radius_ * 1.e-10) {
            return glm::dvec3(0.);
        }
        const auto normal =
            input.normal_ * std::cos(input.angle_) - along * (std::sin(input.angle_) / travel);
        return normal * (-glm::dot(input.offset_, normal) * input.strength_);
    }
    case Tool::PLATEAU:
    case Tool::FLATTEN: return Flatten(input);
    case Tool::FILL:
    case Tool::SCRAPE:
    case Tool::TRIM:    {
        const bool below = (input.tool_ == Tool::FILL) == (input.strength_ > 0);
        if (below != (input.height_ < 0)) {
            return glm::dvec3(0.0);
        }
        return input.normal_ * (-input.height_ * std::abs(input.strength_));
    }
    case Tool::SCRAPE_MULTIPLANE: {
        const auto across = glm::cross(input.normal_, input.drag_);
        if (glm::length(across) <= 1.e-10 * input.radius_) {
            return glm::dvec3(0.0);
        }
        const auto   side  = glm::normalize(across);
        const double x     = glm::dot(side, tangent);
        const double slope = input.slopes_[x > 0 ? 1 : 0];
        const double gap   = input.height_ - slope * x;
        if (gap <= 0.) {
            return glm::dvec3(0.);
        }
        return (input.normal_ - slope * side) *
               (-gap * std::abs(input.strength_) / (1.0 + slope * slope));
    }
    default: return Transform(input);
    }
}

}
