/**
 * @file sweep-frame.cc
 * @brief Transport a stable cross-section frame along an open or closed centerline.
 */

#include "sweep-frame.h"
#include "surface.h"

#include <glm/geometric.hpp>

#include <algorithm>

namespace XOS::Nerion::Detail {
namespace {

/**
 * @brief Rotate a direction using Rodrigues' formula.
 * @param value Vector to rotate.
 * @param axis Rotation unit axis.
 * @param angle Signed angle in radians.
 * @return Rotated vector.
 */
[[nodiscard]] glm::dvec3 Rotate(glm::dvec3 value, glm::dvec3 axis, double angle) {
    const auto cosine = std::cos(angle);
    return cosine * value + std::sin(angle) * glm::cross(axis, value) +
           (1 - cosine) * glm::dot(axis, value) * axis;
}

/**
 * @brief Sample a finite centerline point without leaking out-of-range parameters.
 * @param path User-authored centerline function.
 * @param u Normalized arc-length coordinate.
 * @param closed Whether parameters outside the domain wrap.
 * @return Finite local-space coordinate.
 */
[[nodiscard]] glm::dvec3 Sample(const std::function<Vec3(double)>& path, double u, bool closed) {
    const auto position = path(closed ? u - std::floor(u) : std::clamp(u, 0.0, 1.0));
    const auto result   = ToDouble(position);
    (void)ToCoordinate(result);
    return result;
}

}  // namespace

/**
 * @brief Parallel transport the initial basis with a small centered tangent difference.
 * @param path Callback returning a centerline position at normalized arc length.
 * @param segments Number of intervals to generate.
 * @param closed Require a closed path and remove the residual twist at the seam.
 * @return Cross-section positions and unit bases in sample order.
 */
std::vector<SweepFrame>
BuildSweepFrames(const std::function<Vec3(double)>& path, unsigned segments, bool closed) {
    if (!path || segments == 0 || (closed && segments < 3)) {
        throw std::invalid_argument("A sweep requires a path and enough longitudinal segments");
    }
    if (closed) {
        const auto first = Sample(path, 0, false);
        const auto last  = Sample(path, 1, false);
        const auto scale = std::max({glm::length(first), glm::length(last), 1.0});
        if (glm::length(last - first) > 1e-6 * scale) {
            throw std::invalid_argument("Closed sweep endpoints must coincide");
        }
    }
    std::vector<SweepFrame> frames;
    frames.reserve(CheckedElements(std::uint64_t{segments} + 1, 1));
    constexpr double kDifference = 0.0001;
    for (unsigned i = 0; i <= segments; ++i) {
        if (closed && i == segments) {
            // The last frame duplicates the first position and tangent exactly.
            frames.push_back(frames.front());
            break;
        }
        const auto u      = double(i) / segments;
        const auto center = Sample(path, u, closed);
        auto delta = Sample(path, u + kDifference, closed) - Sample(path, u - kDifference, closed);
        if (glm::dot(delta, delta) == 0) {
            // A wider difference is useful when the callback stores quantized positions.
            const auto step = 0.5 / segments;
            delta           = Sample(path, u + step, closed) - Sample(path, u - step, closed);
        }
        if (glm::dot(delta, delta) == 0) {
            throw std::invalid_argument("Sweep path needs a nonzero tangent at each section");
        }
        const auto tangent = glm::normalize(delta);
        frames.push_back({center, tangent});
    }

    auto&    first = frames.front();
    unsigned least = 0;
    for (unsigned axis = 1; axis < 3; ++axis) {
        if (std::abs(first.tangent_[axis]) <= std::abs(first.tangent_[least])) {
            least = axis;
        }
    }
    glm::dvec3 axis{};
    axis[least]     = 1;
    first.normal_   = glm::normalize(first.tangent_ * glm::dot(first.tangent_, axis) - axis);
    first.binormal_ = glm::cross(first.tangent_, first.normal_);

    for (std::size_t i = 1; i < frames.size(); ++i) {
        const auto& previous  = frames[i - 1];
        auto&       current   = frames[i];
        const auto  turn      = glm::cross(previous.tangent_, current.tangent_);
        const auto  magnitude = glm::length(turn);
        auto        normal    = previous.normal_;
        if (magnitude > 1e-12) {
            const auto angle = std::atan2(magnitude, glm::dot(previous.tangent_, current.tangent_));
            normal           = Rotate(normal, turn / magnitude, angle);
        }
        // Keep the section perpendicular even after a long sequence of nearly straight samples.
        current.binormal_ = glm::normalize(glm::cross(current.tangent_, normal));
        current.normal_   = glm::cross(current.binormal_, current.tangent_);
    }

    if (closed) {
        const auto& last  = frames.back();
        const auto  angle = std::atan2(
            glm::dot(first.tangent_, glm::cross(last.normal_, first.normal_)),
            glm::dot(last.normal_, first.normal_));
        for (unsigned i = 1; i < segments; ++i) {
            auto& frame     = frames[i];
            frame.normal_   = Rotate(frame.normal_, frame.tangent_, angle * i / segments);
            frame.binormal_ = glm::cross(frame.tangent_, frame.normal_);
        }
        frames.back() = frames.front();
    }
    return frames;
}

}  // namespace XOS::Nerion::Detail
