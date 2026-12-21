/**
 * @file curve-partition.h
 * @brief Streams the ordered Bezier leaves used by SmCurveCache.
 * @details C++20 adaptation of NVIDIA USD BRep v1.0.1 SMLib. See solid/NOTICE.
 */

#ifndef TS_SOLID_CURVE_CURVE_PARTITION_H
#define TS_SOLID_CURVE_CURVE_PARTITION_H

#include "curve.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid::Detail {

/**
 * @brief Builds the leaves of one curve cache with a caller-owned storage policy.
 * @details Each accepted interval and control row is borrowed only during its callback.
 */
template <class Visitor>
class CurvePartition {
public:

    /**
     * @brief Binds the maximum accumulated angle and leaf consumer for this traversal.
     * @param degrees Angular tolerance in degrees.
     * @param visitor Borrowed consumer called in increasing native parameter order.
     */
    CurvePartition(double degrees, const Visitor& visitor) noexcept
        : degrees_(degrees), visitor_(visitor) {
    }

    /**
     * @brief Extracts consecutive Bezier polygons with shared inserted controls.
     * @param curve Spatial spline.
     * @param range Requested measurement limits.
     * @param divisor Ratio of the five-chord length to the chord height limit.
     * @return False for a discontinuous interior knot.
     */
    [[nodiscard]] bool Build(const Curve& curve, glm::dvec2 range, double divisor) {
        width_           = range.y - range.x;
        count_           = 0;
        const auto first = curve.Point(range.x);
        if (!first) {
            return false;
        }
        auto   previous = *first;
        double length   = 0.;
        for (unsigned i = 1; i <= 5; ++i) {
            const auto p = curve.Point(i == 5 ? range.y : range.x + (double(i) / 5.) * width_);
            if (!p) {
                return false;
            }
            length += glm::distance(previous, *p);
            previous = *p;
        }
        const double chord = length / divisor;
        limit_             = chord * chord;

        const auto        knots    = curve.Space().Knots();
        const auto        controls = curve.Controls();
        const std::size_t degree   = curve.Space().Degree();
        Polygon           row, next;
        std::copy_n(controls.begin(), degree + 1, row.begin());
        for (std::size_t start = degree; start < controls.size() && knots[start] < range.y;) {
            auto end = start + 1;
            while (end + 1 < knots.size() && knots[end + 1] == knots[end]) {
                ++end;
            }
            const auto       mult  = end - start;
            const bool       final = end >= controls.size();
            const auto       depth = mult < degree ? degree - mult : 0;
            const glm::dvec2 span{knots[start], knots[end]};
            if (mult > degree && !final && span.y > range.x && span.y < range.y) {
                return false;
            }

            /*
             * Insert the right knot to degree multiplicity. The saved corner of
             * each row seeds the next segment, even before the requested interval.
             */
            std::array<double, 17> alpha;
            for (auto i = degree; i > mult; --i) {
                alpha[i - mult - 1] = (span.y - span.x) / (knots[start + i] - span.x);
            }
            for (std::size_t i = 1; i <= depth; ++i) {
                for (auto j = degree; j >= mult + i; --j) {
                    const auto f = alpha[j - mult - i];
                    row[j]       = f * row[j] + (1. - f) * row[j - 1];
                }
                next[depth - i] = row[degree];
            }

            if (span.y > range.x) {
                auto clip  = span;
                auto poles = std::span(row).first(degree + 1);
                if (span.x < range.x - kZero || span.y > range.y + kZero) {
                    clip = {std::max(span.x, range.x), std::min(span.y, range.y)};
                    if (clip.y - clip.x >= kZero * (1. + std::abs(clip.y) + std::abs(clip.x))) {
                        Trim(poles, span, clip);
                    } else {
                        clip.y = clip.x;
                    }
                }
                if (clip.x < clip.y) {
                    Visit(poles, clip, true, final);
                }
            }
            if (final) {
                break;
            }
            std::copy_n(next.begin(), depth, row.begin());
            std::copy_n(
                controls.begin() + end - degree + depth, degree + 1 - depth, row.begin() + depth);
            start = end;
        }
        return true;
    }

private:

    /**
     * @brief Numerical zero and maximum local polygon size for degrees up to sixteen.
     */
    static constexpr double kZero = 1.e-12;
    using Polygon                 = std::array<glm::dvec4, 17>;

    /**
     * @brief Turning limit, borrowed output visitor, original width and squared chord tolerance.
     */
    double         degrees_;
    const Visitor& visitor_;
    double         width_ = 0., limit_ = 0.;

    /**
     * @brief Number of emitted leaves for the null-curve exception.
     */
    std::size_t count_ = 0;

    /**
     * @brief Result of the SMLib control polygon tests for an exact spline span.
     */
    enum class Decision {
        /**
         * @brief Both chord height and accumulated turning are within tolerance.
         */
        Accept,
        /**
         * @brief A tolerance requires a midpoint split unless the step limit applies.
         */
        Split,
        /**
         * @brief All controls coincide within numerical zero.
         */
        Null
    };

    /**
     * @brief Checks the chord height and accumulated turning angle of a Bezier control polygon.
     * @param poles Homogeneous controls.
     * @param limit Squared chord height tolerance.
     * @param turning Accumulated turn in degrees at acceptance or a failed angle test.
     * @return Leaf, subdivision or degenerate segment.
     */
    Decision Inspect(std::span<const glm::dvec4> poles, double limit, double& turning)
        const noexcept {
        const auto project = [&](std::size_t i) { return glm::dvec3(poles[i]) / poles[i].w; };
        const auto origin  = project(0);
        auto       last    = poles.size() - 1;
        auto       axis    = project(last) - origin;

        /*
         * A closed polygon may have coincident endpoints. Use the last usable
         * baseline before declaring the entire polygon null.
         */
        while (glm::dot(axis, axis) < 1.e-24) {
            if (--last == 0) {
                return Decision::Null;
            }
            axis = project(last) - origin;
        }

        /*
         * Ignore short edges only for the turning test. Their endpoints still
         * contribute to the maximum height above the baseline.
         */
        glm::dvec3 previous(0.), point = origin;
        double     angle = 0., height = 0.;
        for (std::size_t i = 1; i < poles.size(); ++i) {
            const auto   next   = project(i);
            const double t      = glm::dot(next - origin, axis) / glm::dot(axis, axis);
            const auto   offset = next - (origin + axis * t);
            height              = std::max(height, glm::dot(offset, offset));
            if (limit != 0. && height > limit) {
                return Decision::Split;
            }
            auto edge           = next - point;
            point               = next;
            const double length = glm::length(edge);
            if (length <
                kZero * (1. + std::max({std::abs(next.x), std::abs(next.y), std::abs(next.z)}))) {
                continue;
            }
            edge /= length;
            if (glm::dot(previous, previous) > 1.e-24) {
                angle += std::acos(std::clamp(glm::dot(edge, previous), -1., 1.));
                if (angle > degrees_ * std::numbers::pi / 180.) {
                    break;
                }
            }
            previous = edge;
        }
        turning = angle * 180. / std::numbers::pi;
        return turning > degrees_ ? Decision::Split : Decision::Accept;
    }

    /**
     * @brief Traverses the left child before the right child using bounded stack polygons.
     * @param poles Mutable scratch controls.
     * @param interval Current parameter range.
     * @param root True on the initial segment.
     * @param final True when the last original segment must represent a null curve.
     */
    void Visit(std::span<glm::dvec4> poles, glm::dvec2 interval, bool root, bool final) {
        double     turning  = 0.;
        const auto decision = Inspect(poles, limit_, turning);
        if (decision == Decision::Null && !(root && final && count_ == 0)) {
            return;
        }

        /*
         * Only descendants use the absolute minimum span width. Both stages
         * enforce the ratio relative to the entire measurement interval.
         */
        const double width = interval.y - interval.x, mid = (interval.x + interval.y) / 2.;
        if ((decision == Decision::Accept && width <= width_) || decision == Decision::Null ||
            width / 2. < width_ * .0001 || (!root && width < 1.e-6) || mid <= interval.x ||
            mid >= interval.y) {
            visitor_(interval, turning, std::span<const glm::dvec4>(poles));
            ++count_;
            return;
        }

        /*
         * The parent row is scratch once the child boundary controls are saved.
         */
        Polygon      left, right;
        const auto   n     = poles.size();
        const double alpha = (mid - interval.x) / width;
        left[0]            = poles.front();
        right[n - 1]       = poles.back();
        for (std::size_t i = 1; i < n; ++i) {
            for (std::size_t j = 0; j < n - i; ++j) {
                poles[j] = alpha * poles[j + 1] + (1. - alpha) * poles[j];
            }
            left[i]          = poles[0];
            right[n - i - 1] = poles[n - i - 1];
        }
        Visit(std::span(left).first(n), {interval.x, mid}, false, false);
        Visit(std::span(right).first(n), {mid, interval.y}, false, false);
    }

    /**
     * @brief Applies the two endpoint insertions of sm_CrvTrim to a single Bezier segment.
     * @param poles Mutable projective polygon.
     * @param source Original span.
     * @param range Clipped interval.
     */
    static void Trim(std::span<glm::dvec4> poles, glm::dvec2 source, glm::dvec2 range) noexcept {
        if (range.x != source.x) {
            const double alpha = (range.x - source.x) / (source.y - source.x);
            for (auto n = poles.size() - 1; n > 0; --n) {
                for (std::size_t j = 0; j < n; ++j) {
                    poles[j] = alpha * poles[j + 1] + (1. - alpha) * poles[j];
                }
            }
        }
        if (range.y != source.y) {
            const double alpha = (range.y - range.x) / (source.y - range.x);
            for (std::size_t i = 1; i < poles.size(); ++i) {
                for (auto j = poles.size() - 1; j >= i; --j) {
                    poles[j] = alpha * poles[j] + (1. - alpha) * poles[j - 1];
                }
            }
        }
    }
};
}

#endif
