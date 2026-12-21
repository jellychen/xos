/**
 * @file radial-tiling.cc
 * @brief Map polar sectors to straight faces and tangent circular fillets.
 */

#include "radial-tiling.h"
#include "inputs.h"

#include <glm/common.hpp>
#include <glm/geometric.hpp>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace XOS::Nerion::Detail {
namespace {

/**
 * @brief A half-turn and a full revolution, in radians.
 */
constexpr float kPi = std::numbers::pi_v<float>, kTurn = 2.f * kPi;

/**
 * @brief One half-face from the bisector to the adjacent sector boundary.
 * @details A fractional last sector has a shorter face. Its corner is shared with
 * a regular face, which changes the tangent point on that face as well.
 */
struct Profile {
    /**
     * @brief Angular span of the flat part, the corner and the quadratic transition.
     */
    float tangent_{}, arc_{}, blend_{};

    /**
     * @brief Compute the half-width at a given apothem.
     * @param height Projected radius in face space.
     * @return Length including the transition from the straight face to the arc.
     */
    [[nodiscard]] float Width(float height) const noexcept {
        return height * std::tan(tangent_) + arc_ + 0.5f * blend_ * (height - 1.f);
    }

    /**
     * @brief Integrate the tangential rate across the straight-to-round transition.
     * @param radius Input polar radius.
     * @param travel Angle from the point of tangency toward the sector divider.
     * @return Positive distance from the bisector in local coordinates.
     */
    [[nodiscard]] float Along(float radius, float travel) const noexcept {
        /*
         * The rate starts at the projected radius and reaches one after the blend.
         * Integrating this linear ramp gives a continuous piecewise quadratic.
         */
        const float start = radius * std::sin(tangent_);
        const float rate  = radius * std::cos(tangent_);
        if (travel < blend_) {
            return start + travel * (rate + 0.5f * (1 - rate) * travel / blend_);
        }
        return start + travel + 0.5f * (rate - 1) * blend_;
    }
};

/**
 * @brief Retain a single immutable polygon construction between samples on a worker.
 */
class Partition final {
public:

    /**
     * @brief Construct regular corners and the optional asymmetric final joint.
     * @param sides Number of sectors, including a possible partial one.
     * @param rounding Fillet fraction, from zero through one.
     */
    Partition(float sides, float rounding)
        : sides_(sides), rounding_(rounding), half_(kPi / sides) {
        /*
         * Intersect the straight face with the line through its tangent point.
         * A sharp two-sided partition is a strip without a finite width.
         */
        regular_          = Face(half_, rounding);
        const float whole = std::floor(sides);
        if (sides == whole) {
            return;
        }

        /*
         * The last face has a smaller angular span. Join it to its neighbor
         * with a circle tangent to both, expressed in the short face's units.
         */
        last_  = kPi - whole * half_;
        ratio_ = std::cos(half_) / std::cos(last_);
        inner_ = Face(last_, rounding);
        outer_ = regular_;
        if (rounding == 0.f || last_ <= 0.f) {
            return;
        }
        corner_radius_ = rounding * std::tan(last_) / std::tan(0.5f * (half_ + last_));
        center_        = Direction(-inner_.arc_) / std::cos(inner_.tangent_) -
                  corner_radius_ * Direction(-last_);
        const auto end     = center_ + corner_radius_ * Direction(half_);
        const auto arc     = std::atan2(end.y, end.x);
        const auto tangent = half_ - arc;
        outer_             = {tangent, arc, arc * std::tan(tangent) / std::tan(half_)};
    }

    /**
     * @brief Check whether a different sample can reuse all angular constants.
     * @param sides Clamped number of sides.
     * @param rounding Clamped corner fraction.
     * @return True for identical constructions.
     */
    [[nodiscard]] bool Matches(float sides, float rounding) const noexcept {
        return sides_ == sides && rounding_ == rounding;
    }

    /**
     * @brief Evaluate all four sockets at one point without allocating storage.
     * @param point Position in the plane relative to the polygon center.
     * @param normalized Map the tangential parameter to the unit interval.
     * @return Local coordinates and metadata for the enclosing segment.
     */
    [[nodiscard]] RadialSegment Project(glm::vec2 point, bool normalized) const noexcept {
        /*
         * Angle division determines the local bisector. The ID uses turns
         * so that the boundary convention agrees with the segment ID socket.
         */
        const float phi        = std::atan2(point.y, point.x);
        const float turn       = point.y < 0 ? 1.f : 0.f;
        const float angle      = phi + turn * kTurn;
        const float start      = std::floor(angle / (2 * half_)) * (2 * half_);
        const float join       = kTurn - 2 * last_;
        const bool  shortFace  = last_ > 0 && angle >= join;
        const bool  asymmetric = last_ > 0 && (shortFace || angle < half_ || angle >= join - half_);
        const float half       = shortFace ? last_ : half_;
        const float delta      = (angle - start) - half;
        const float gap        = half - std::abs(delta);
        const float radius     = glm::length(point);
        const auto& face       = shortFace ? inner_ : asymmetric ? outer_ : regular_;
        const float units      = shortFace ? ratio_ : 1.f;
        RadialSegment result;
        result.id_       = std::floor(sides_ * (phi / kTurn + turn));
        result.rotation_ = start + half;
        result.width_    = shortFace ? units * inner_.Width(1 / units) : regular_.Width(1);

        /*
         * Flat faces are projections onto an orthogonal local basis.
         * The bevel replaces only the portion beyond the tangent point.
         */
        float depth = radius * std::cos(delta);
        float along = radius * std::sin(std::abs(delta));
        float span  = face.Width(depth);
        if (sides_ == 2.f && rounding_ == 0.f) {
            result.width_ = 0;
            span          = 1;
        } else if (rounding_ == 1.f && last_ == 0) {
            depth = radius;
            along = std::abs(delta);
            span  = half;
        } else if (rounding_ > 0 && gap < face.arc_ && face.arc_ > 0) {
            /*
             * Intersect the input ray with the circular fillet. A regular
             * neighbor of the short face uses the same circle reflected
             * about the divider, but retains regular tangential units.
             */
            const auto center =
                asymmetric ? center_ : glm::vec2{(1 - rounding_) / std::cos(half_), 0};
            const float size       = asymmetric ? corner_radius_ : rounding_;
            const float projection = glm::dot(center, Direction(shortFace ? -gap : gap));
            const float chord  = size * size + projection * projection - glm::dot(center, center);
            const float hit    = projection + std::sqrt(std::max(0.f, chord));
            const float travel = face.arc_ - gap;
            along              = face.Along(radius, travel);
            if (chord >= 0.f && hit != 0.f) {
                depth = radius / hit * (asymmetric && !shortFace ? ratio_ : 1.f);
                span =
                    glm::mix(face.Width(depth), face.Along(radius, face.arc_), travel / face.arc_);
            } else {
                /*
                 * The rounded strip can miss the corner circle entirely. Its
                 * raw tangent is still defined, but normalization also uses
                 * the missing intersection. Keep the mask until color output.
                 */
                result.missing_ = normalized && radius != 0.f ? 3u : 2u;
            }
        }

        /*
         * The origin has no tangent direction. Only raw coordinates shift
         * the unit contour to radial zero. X runs along the face and Y outward.
         */
        along = radius == 0 ? 0.f : std::copysign(along, delta);
        result.coordinates_ =
            normalized ? glm::vec2{0.5f + 0.5f * (span != 0 ? along / span : 0.f), units * depth}
                       : glm::vec2{units * along, units * depth - 1};
        if (result.missing_) {
            result.coordinates_.y = 0.f;
            if (result.missing_ & 1u) {
                result.coordinates_.x = 0.f;
            }
        }
        return result;
    }

private:

    /**
     * @brief Construct the angular decomposition of a symmetric half-face.
     * @param half Angle from the bisector to the nearest divider.
     * @param rounding Fraction of the original corner to replace with an arc.
     * @return Angular spans of the flat and curved portions and their transition.
     */
    static Profile Face(float half, float rounding) noexcept {
        /*
         * The arc is the shared boundary of the two regions. Derive the tangent
         * from that rounded boundary too. An ulp here changes tan near pi/2.
         */
        const float arc = rounding == 0.f ? 0.f : half - std::atan((1 - rounding) * std::tan(half));
        return {half - arc, arc, (1 - rounding) * arc};
    }

    /**
     * @brief Convert a polar angle to a unit tangent or ray direction.
     * @param angle Counterclockwise angle from positive X.
     * @return Unit vector in the tiling plane.
     */
    static glm::vec2 Direction(float angle) noexcept {
        return {std::cos(angle), std::sin(angle)};
    }

    /**
     * @brief Shape controls and half-angles of regular and fractional sectors.
     */
    float sides_, rounding_, half_, last_{};

    /**
     * @brief Apothem ratio, common corner radius and center in short-face units.
     */
    float     ratio_{1}, corner_radius_{};
    glm::vec2 center_{};

    /**
     * @brief Ordinary half-face and the two half-faces sharing the final joint.
     */
    Profile regular_{}, inner_{}, outer_{};
};

}  // namespace

/**
 * @brief Resolve linked controls and reuse the current worker's polygon if unchanged.
 * @param inputs Shape parameters evaluated at the sample.
 * @param point Coordinates relative to the tiling center.
 * @return All four sector outputs for this point.
 * @throws std::domain_error For nonfinite or unresolved inputs.
 */
RadialSegment RadialPattern(const Inputs& inputs, glm::vec2 point) {
    /*
     * Validate before constructing the angular basis. Cache numeric data
     * only so worker state never retains a material or texture owner.
     */
    const float sides    = std::max(inputs.Scalar("sides", 5), 2.f);
    const float rounding = std::clamp(inputs.Scalar("roundness", 0), 0.f, 1.f);
    if (!std::isfinite(sides + rounding) || !std::isfinite(glm::dot(point, point))) {
        throw std::domain_error("Invalid radial tiling geometry");
    }
    thread_local Partition shape{sides, rounding};
    if (!shape.Matches(sides, rounding)) {
        shape = Partition{sides, rounding};
    }
    return shape.Project(point, inputs.Property("normalize", false));
}

}  // namespace XOS::Nerion::Detail
