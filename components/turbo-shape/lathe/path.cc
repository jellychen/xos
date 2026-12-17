/**
 * @file path.cc
 * @brief Maintains shared knots and rejects incomplete cubic path operations.
 */

#include "path.h"

#include <stdexcept>

namespace XOS::TS::Lathe {

/**
 * @brief Reconstructs a cubic from a shared start knot and three following controls.
 * @param index Zero-based curve number.
 * @return An independent evaluator for the requested span.
 * @throws std::out_of_range When the curve does not exist.
 */
Math::CurveBezier Path::CurveAt(size_t index) const {
    if (index >= CurvesCount()) {
        throw std::out_of_range("Lathe curve index outside profile");
    }

    const auto*       span = controls_.data() + index * 3;
    Math::CurveBezier curve;
    curve.Set(span[0], span[1], span[2], span[3]);
    return curve;
}

/**
 * @brief Establishes the only start knot of a continuous path.
 * @param point First point in radius-height coordinates.
 * @throws std::runtime_error If the profile was already started.
 */
void Path::MoveTo(const glm::vec2& point) {
    if (!controls_.empty()) {
        throw std::runtime_error("Clear the lathe path before starting another profile");
    }
    controls_.push_back(point);
}

/**
 * @brief Appends all three new controls together to preserve the span count on allocation failure.
 * @param first Outgoing handle at the current endpoint.
 * @param second Incoming handle at the new endpoint.
 * @param end New endpoint.
 * @throws std::runtime_error If the initial knot is missing.
 */
void Path::BezierTo(const glm::vec2& first, const glm::vec2& second, const glm::vec2& end) {
    if (controls_.empty()) {
        throw std::runtime_error("Start the lathe path before adding a curve");
    }

    const auto& start = controls_.back();
    if (Math::Equals(start, end) && Math::Equals(start, first) && Math::Equals(start, second)) {
        return;
    }
    controls_.insert(controls_.end(), {first, second, end});
}

}
