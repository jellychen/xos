/**
 * @file tube-path.cc
 * @brief Samples cubic paths by arc length and transports rotation-minimizing frames.
 */

#include "tube-frame.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <numbers>

#include <glm/geometric.hpp>

namespace XOS::TS::Lathe::Detail {

namespace {

using Vector                = glm::dvec3;
constexpr double kTurn      = 2 * std::numbers::pi;
constexpr size_t kIntervals = 24;

/**
 * @brief One cubic in power basis and its monotone arc length table.
 */
struct Segment {
    /**
     * @brief Polynomial coefficients in increasing degree.
     */
    std::array<Vector, 4> coefficients_;

    /**
     * @brief Cumulative chord lengths at uniform parameter steps.
     */
    std::array<double, kIntervals + 1> lengths_{};

    /**
     * @brief Cumulative length of the spine up to the end of this interval.
     */
    double end_ = 0;

    /**
     * @brief Evaluates the polynomial by Horner's rule.
     * @param t Local curve parameter.
     * @return Position in object space.
     */
    [[nodiscard]] Vector At(double t) const {
        const auto& c = coefficients_;
        return c[0] + t * (c[1] + t * (c[2] + t * c[3]));
    }

    /**
     * @brief Inverts the arc table while skipping any stationary intervals.
     * @param fraction Relative arc length in [0, 1].
     * @return Position on the original polynomial.
     */
    [[nodiscard]] Vector Sample(double fraction) const {
        if (fraction == 0 || fraction == 1) {
            return At(fraction);
        }
        const double target = lengths_.back() * fraction;
        const auto   high   = std::upper_bound(lengths_.begin(), lengths_.end(), target);
        if (high == lengths_.end()) {
            return At(1);
        }
        const double blend = (target - high[-1]) / (*high - high[-1]);
        return At((double(high - lengths_.begin() - 1) + blend) / kIntervals);
    }
};

/**
 * @brief Converts a local cubic to a common basis and measures its arc.
 * @param path Controls in path order.
 * @param i Starting index of the span.
 * @param options Curve family and endpoint policy.
 * @param segment Destination coefficients and arc table.
 * @return True for a nonconstant, finite interval.
 */
bool Prepare(
    std::span<const TubePoint> path,
    size_t                     i,
    const TubeOptions&         options,
    Segment&                   segment) {
    const size_t count = path.size();
    const size_t j     = (i + 1) % count;
    const Vector a(path[i].position_), b(path[j].position_);
    if (a == b) {
        return false;
    }
    const Vector p =
        i || options.closed_ ? Vector(path[(i + count - 1) % count].position_) : 2.0 * a - b;
    const Vector q =
        j + 1 < count || options.closed_ ? Vector(path[(j + 1) % count].position_) : 2.0 * b - a;
    auto& c = segment.coefficients_;
    switch (options.spline_) {
    case TubeSpline::CATMULL_ROM:
        c = {a, (b - p) * .5, p - 2.5 * a + 2.0 * b - q * .5, (3.0 * (a - b) + q - p) * .5};
        break;
    case TubeSpline::B_SPLINE:
        c = {
            (p + 4.0 * a + b) / 6.0,
            (b - p) * .5,
            (p - 2.0 * a + b) * .5,
            (3.0 * (a - b) + q - p) / 6.0};
        break;
    case TubeSpline::BEZIER: {
        const Vector out(path[i].outgoing_), in(path[j].incoming_);
        c = {a, 3.0 * out, 3.0 * (b - a + in - 2.0 * out), 2.0 * (a - b) + 3.0 * (out - in)};
        break;
    }
    case TubeSpline::LINEAR: c = {a, b - a, Vector(0), Vector(0)}; break;
    default:                 return false;
    }

    Vector previous = c[0];
    for (size_t k = 1; k <= kIntervals; ++k) {
        const Vector point  = segment.At(double(k) / kIntervals);
        segment.lengths_[k] = segment.lengths_[k - 1] + glm::length(point - previous);
        previous            = point;
    }
    return std::isfinite(segment.lengths_.back()) && segment.lengths_.back() > 0;
}

/**
 * @brief Rotates a transverse axis along the shortest arc between adjacent tangents.
 * @param axis Unit vector perpendicular to from.
 * @param from Previous unit tangent.
 * @param to Next unit tangent.
 * @return Transported unit vector, or zero at a reversal.
 */
Vector Transport(const Vector& axis, const Vector& from, const Vector& to) {
    const double denominator = 1 + glm::dot(from, to);
    if (denominator <= 1.e-12) {
        return Vector(0);
    }
    const Vector next = axis - (glm::dot(axis, to) / denominator) * (from + to);
    return glm::normalize(next - glm::dot(next, to) * to);
}

/**
 * @brief Computes normalized lengths, bisecting tangents and periodic frames.
 * @param frames Generated centerline with no duplicated seam sample.
 * @param closed Whether the last segment returns to the first frame.
 * @return False on a cusp or collapsed interval.
 */
bool Orient(std::vector<TubeFrame>& frames, bool closed) {
    const size_t count = frames.size();
    Vector       previous(0);
    double       length = 0;
    if (closed) {
        previous = glm::normalize(frames.front().center_ - frames.back().center_);
    }
    for (size_t i = 0; i < count; ++i) {
        auto& frame     = frames[i];
        frame.distance_ = length;
        if (i + 1 == count && !closed) {
            frame.y_ = previous;
            break;
        }
        const Vector delta = frames[(i + 1) % count].center_ - frame.center_;
        const double step  = glm::length(delta);
        if (!(step > 0) || !std::isfinite(step)) {
            return false;
        }
        const Vector direction = delta / step;
        if (!(glm::dot(previous, direction) > -1 + 1.e-12)) {
            return false;
        }
        frame.y_ = glm::normalize(previous + direction);
        previous = direction;
        length += step;
    }

    /*
     * Temporarily store tangents in y. Project the least aligned axis onto
     * the first normal plane to avoid any division by a small cross product.
     */
    const Vector first    = frames.front().y_;
    const auto   absolute = glm::abs(first);
    Vector       seed(0);
    seed
        [absolute.x <= absolute.y && absolute.x <= absolute.z
             ? 0
             : (absolute.y <= absolute.z ? 1 : 2)] = 1;
    frames.front().x_ = glm::normalize(seed - glm::dot(seed, first) * first);
    for (size_t i = 1; i < count; ++i) {
        const auto& last  = frames[i - 1];
        auto&       frame = frames[i];
        frame.x_          = Transport(last.x_, last.y_, frame.y_);
        if (!(glm::dot(frame.x_, frame.x_) > 0)) {
            return false;
        }
    }

    double correction = 0;
    if (closed) {
        const Vector end = Transport(frames.back().x_, frames.back().y_, first);
        if (!(glm::dot(end, end) > 0)) {
            return false;
        }
        const Vector start = frames.front().x_;
        correction = std::atan2(glm::dot(first, glm::cross(end, start)), glm::dot(end, start));
    }
    for (auto& frame : frames) {
        frame.distance_ /= length;
        const Vector tangent = frame.y_;
        const double angle   = frame.distance_ * correction;
        if (angle != 0) {
            frame.x_ = std::cos(angle) * frame.x_ + std::sin(angle) * glm::cross(tangent, frame.x_);
        }
        frame.y_ = glm::cross(tangent, frame.x_);
    }
    return true;
}

/**
 * @brief Rotates the cross section without introducing cumulative drift.
 * @param frame Orthonormal section to rotate.
 * @param angle Absolute rotation in radians.
 */
void Rotate(TubeFrame& frame, double angle) {
    if (angle != 0) {
        const double sine = std::sin(angle), cosine = std::cos(angle);
        const auto   x = frame.x_;
        frame.x_       = cosine * x + sine * frame.y_;
        frame.y_       = cosine * frame.y_ - sine * x;
    }
}

}

/**
 * @brief Allocates divisions by arc length while retaining each span boundary.
 * @param path Nonempty input with at least two controls.
 * @param options Curve family, taper, density and optional spiral.
 * @param sides Number of samples per section.
 * @param frames Output with unit axes and radius in object units.
 * @return False on an invalid curve or exceeded budget.
 */
bool SampleTube(
    std::span<const TubePoint> path,
    const TubeOptions&         options,
    size_t                     sides,
    std::vector<TubeFrame>&    frames) {
    const size_t spans = path.size() - !options.closed_;
    const size_t limit = std::min<size_t>(options.max_faces_, (UINT32_MAX - 1) / 4) / sides;
    if (spans > limit || options.divisions_ > limit ||
        (options.divisions_ && options.divisions_ < spans)) {
        return false;
    }
    std::vector<Segment> curves(spans);
    double               length = 0;
    for (size_t i = 0; i < spans; ++i) {
        auto& curve = curves[i];
        if (!Prepare(path, i, options, curve)) {
            return false;
        }
        length += curve.lengths_.back();
        curve.end_ = length;
    }

    double chord = 2 * std::sin(std::numbers::pi / sides);
    if (!options.profile_.empty()) {
        double perimeter = 0;
        auto   last      = Vector(options.profile_.back(), 0);
        for (auto p : options.profile_) {
            const Vector current(p, 0);
            perimeter += glm::length(current - last);
            last = current;
        }
        chord = perimeter / sides;
    }
    const double turns  = std::abs(options.spiral_angle_) / kTurn;
    const double radial = options.spiral_offset_ * std::max(1.f, options.spiral_scale_);
    const double spiral = options.spiral_offset_ == 0
                              ? 0
                              : std::hypot(
                                    radial * turns * kTurn,
                                    options.spiral_offset_ * (double(options.spiral_scale_) - 1));
    frames.reserve((options.divisions_ ? options.divisions_ : spans) + 1);
    for (size_t i = 0; i < spans; ++i) {
        const auto&  curve  = curves[i];
        const auto&  a      = path[i];
        const auto&  b      = path[(i + 1) % path.size()];
        const double arc    = curve.lengths_.back();
        const double weight = arc / length;
        size_t       steps;
        double       stretch = 0, ratio = 0;
        if (options.divisions_) {
            const size_t extra = options.divisions_ - spans;
            const size_t end   = i + 1 + size_t(std::round(extra * (curve.end_ / length)));
            steps              = end - frames.size();
        } else {
            /*
             * Equal steps in the integral of ds / radius give shorter quads
             * at the thin end of a taper. Invert it with expm1 near unity.
             */
            const auto taper = [&](double distance) {
                return std::lerp(1.0, double(options.end_scale_), distance / length);
            };
            const double start  = a.radius_ * taper(curve.end_ - arc);
            const double end    = b.radius_ * taper(curve.end_);
            double       radius = start;
            if (start != end) {
                stretch = std::log(end / start);
                ratio   = std::expm1(stretch);
                if (stretch != 0) {
                    radius = (end - start) / stretch;
                }
            }
            const double angle = std::abs(double(b.tilt_) - a.tilt_ + weight * options.twist_);
            const bool   bore  = options.inner_ratio_ > 0 && !options.closed_;
            const size_t minimum =
                1 + (bore && !i && options.cap_start_ && !options.hole_start_) +
                (bore && i + 1 == spans && options.cap_end_ && !options.hole_end_);
            const double target = std::max(
                {double(minimum),
                 std::round(std::hypot(arc, weight * spiral) / (radius * chord)),
                 std::ceil(angle / chord),
                 spiral > 0 ? std::ceil(weight * turns * 12) : 0.0});
            if (!std::isfinite(target) || target > limit - frames.size()) {
                return false;
            }
            steps = size_t(target);
        }
        for (size_t k = 0; k < steps; ++k) {
            const double u = double(k) / steps;
            const double t = stretch == 0 ? u : std::expm1(stretch * u) / ratio;
            frames.push_back({curve.Sample(t), {}, {}, 0, 0, i, t});
        }
    }
    if (!options.closed_) {
        frames.push_back({Vector(path.back().position_), {}, {}, 0, 0, spans - 1, 1});
    }
    if (!Orient(frames, options.closed_)) {
        return false;
    }
    if (options.spiral_offset_ != 0) {
        for (auto& frame : frames) {
            const double t = frame.distance_;
            const double offset =
                options.spiral_offset_ * std::lerp(1.0, double(options.spiral_scale_), t);
            Rotate(frame, options.spiral_phase_ + options.spiral_angle_ * t);
            frame.center_ += frame.x_ * offset;
        }
        if (!Orient(frames, options.closed_)) {
            return false;
        }
    }
    for (auto& frame : frames) {
        const auto&  a = path[frame.segment_];
        const auto&  b = path[(frame.segment_ + 1) % path.size()];
        const double t = frame.fraction_;
        frame.radius_  = std::lerp(double(a.radius_), double(b.radius_), t) *
                        std::lerp(1.0, double(options.end_scale_), frame.distance_);
        Rotate(
            frame,
            std::lerp(double(a.tilt_), double(b.tilt_), t) + options.twist_ * frame.distance_);
    }
    return true;
}

}
