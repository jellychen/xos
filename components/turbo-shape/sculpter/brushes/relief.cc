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
        return input.normal_ *
               ((target - input.accumulated_) * std::abs(input.strength_) * input.falloff_);
    }
    case Tool::CLAY: return Clay(input);
    case Tool::CLAY_STRIPS:
        return input.normal_ *
               (std::max(
                    0.0,
                    0.15 * input.radius_ - std::copysign(1.0, input.strength_) * input.height_) *
                input.strength_);
    case Tool::CLAY_THUMB: {
        const double tilt = glm::dot(tangent, input.drag_) / input.radius_;
        return input.normal_ * ((0.1 * input.radius_ + tilt - input.height_) * input.strength_);
    }
    case Tool::FLATTEN: return Flatten(input);
    case Tool::FILL:
        return input.height_ <= 0.0 ? -input.normal_ * input.height_ * input.strength_
                                    : glm::dvec3(0.0);
    case Tool::SCRAPE:  return Scrape(input);
    case Tool::PLATEAU:
    case Tool::TRIM:    {
        Input shifted = input;
        shifted.height_ += (input.tool_ == Tool::TRIM ? 0.06 : -0.05) * input.radius_;
        return input.tool_ == Tool::TRIM ? Scrape(shifted) : Fill(shifted);
    }
    case Tool::SCRAPE_MULTIPLANE: {
        /*
         * The two clipping planes meet along the stroke tangent.
         */
        auto across = glm::cross(input.normal_, input.drag_);
        if (!(glm::length(across) > 0)) {
            across = glm::cross(
                input.normal_,
                std::abs(input.normal_.x) < 0.9 ? glm::dvec3(1, 0, 0) : glm::dvec3(0, 1, 0));
        }
        if (!(glm::length(across) > 0)) {
            return glm::dvec3(0.0);
        }
        Input side = input;
        side.height_ += 0.25 * std::abs(glm::dot(tangent, glm::normalize(across)));
        return Scrape(side);
    }
    default: return Transform(input);
    }
}

}
