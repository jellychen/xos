/**
 * @file point-solve.cc
 * @brief Evaluates bounded point minima with normal and tangent plane steps.
 * @details C++20 adaptation of NVIDIA USD BRep v1.0.1 SMLib. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "point-solve.h"

#include "solid/nurbs/homogeneous.h"

#include <algorithm>
#include <cmath>

#include <glm/common.hpp>
#include <glm/geometric.hpp>
#include <glm/vector_relational.hpp>

namespace XOS::TS::Solid::Detail {

namespace {
using UV                  = glm::dvec2;
using Point               = glm::dvec3;
constexpr double kZero    = 1.e-12;
constexpr double kSquared = 1.e-24;
constexpr double kLoose   = 1.e-6 * 100.;

/**
 * @brief Cached position, differential and normalized normality equations.
 */
struct Sample {
    UV         uv_;
    SurfaceJet jet_;
    Point      gap_;
    UV         residual_;
    double     distance_, score_;
    glm::ivec2 hits_{};
    bool       suspect_ = false;

    /**
     * @brief Checks coincidence or stationarity at a regular point.
     * @param tolerance Distance and residual threshold.
     * @return True when either test succeeds.
     */
    [[nodiscard]] bool Converged(double tolerance) const noexcept {
        return distance_ < tolerance || score_ < tolerance;
    }
};

/**
 * @brief Scratch state for one local minimum search.
 */
class Projection {
public:

    /**
     * @brief Binds the patch and rectangular search domain.
     * @param patch Borrowed evaluator.
     * @param target Point to minimize against.
     * @param low Domain minimum.
     * @param high Domain maximum.
     * @param bilinear Whether the net has two poles per axis.
     */
    Projection(TensorEvaluator& patch, Point target, UV low, UV high, bool bilinear) noexcept
        : patch_(patch),
          target_(target),
          low_(low),
          high_(high),
          limit_((bilinear ? 2. : .4) * (high - low)),
          tight_(
              kZero *
              (1. + std::max({std::abs(target.x), std::abs(target.y), std::abs(target.z)}))) {
    }

    /**
     * @brief Iterates the normality equations with bounded fallback steps.
     * @param seed Initial parameter estimate.
     * @return Last candidate unless a surface evaluation failed.
     */
    [[nodiscard]] std::optional<PointMinimum> Run(UV seed) const noexcept {
        Sample current;
        if (!Evaluate(glm::clamp(seed, low_, high_), current)) {
            return {};
        }
        if (!current.Converged(kZero / 1000.)) {
            for (int i = 0; i < 35; ++i) {
                Sample     next    = current;
                const bool proceed = Advance(current, next, i);
                current            = next;
                if (current.Converged(tight_)) {
                    break;
                }
                if (OnBoundary(current)) {
                    Snap(current);
                    break;
                }
                if (!proceed) {
                    break;
                }
            }
        }
        return PointMinimum{current.uv_, current.distance_};
    }

private:

    /**
     * @brief Refreshes the shared second derivative evaluation at one parameter.
     * @param uv New position.
     * @param sample State retaining the iteration flags.
     * @return True for a finite regular evaluation.
     */
    bool Evaluate(UV uv, Sample& sample) const noexcept {
        const auto j = patch_.Extrapolate(uv.x, uv.y, true);
        if (!j) {
            return false;
        }
        const auto   gap = j->point_ - target_;
        const double a = glm::length(j->du_), b = glm::length(j->dv_);
        sample.uv_       = uv;
        sample.jet_      = *j;
        sample.gap_      = gap;
        sample.distance_ = glm::length(gap);
        sample.residual_ = {
            glm::dot(gap, j->du_) / std::max(.0001, a), glm::dot(gap, j->dv_) / std::max(.0001, b)};
        sample.score_ = std::abs(sample.residual_.x) + std::abs(sample.residual_.y);
        return std::isfinite(sample.distance_) && std::isfinite(sample.score_);
    }

    /**
     * @brief Solves the two normality equations, optionally omitting curvature.
     * @param from Current evaluation.
     * @param plane Use only first derivatives.
     * @param next Candidate to update.
     * @return True for a nonsingular finite step.
     */
    bool Step(const Sample& from, bool plane, Sample& next) const noexcept {
        const auto&  j = from.jet_;
        const double a = glm::length(j.du_), b = glm::length(j.dv_);
        if (a < kZero || b < kZero) {
            return false;
        }
        const Point  u = j.du_ / a, v = j.dv_ / b;
        const auto   gap = from.gap_;
        const double f = glm::dot(gap, u), g = glm::dot(gap, v);
        double       fu = glm::dot(j.du_, u), fv = glm::dot(j.dv_, u), gu = glm::dot(j.du_, v),
               gv       = glm::dot(j.dv_, v);
        const auto term = [&](Point n, double length, Point second) {
            return glm::dot(gap, (second - glm::dot(n, second) * n) / length);
        };
        const double du = term(u, a, j.duu_), dv = term(v, b, j.dvv_);
        next.suspect_ = next.suspect_ || du < -.9 * fu || dv < -.9 * gv;
        if (!plane) {
            fu += std::max(du, -.9 * fu);
            gv += std::max(dv, -.9 * gv);
            fv += term(u, a, j.duv_);
            gu += term(v, b, j.duv_);
        }
        const double det = fu * gv - gu * fv;
        const UV     numerator(-(f * gv - g * fv), -(fu * g - gu * f));
        if (std::abs(det) <= kZero * std::abs(numerator.x) ||
            std::abs(det) <= kZero * std::abs(numerator.y)) {
            return false;
        }
        return Adjust(from.uv_, from.uv_ + numerator / det, next);
    }

    /**
     * @brief Limits the step and compares independent and proportional boundary clips.
     * @param start Previous position.
     * @param raw Proposed position.
     * @param next Adjusted candidate.
     * @return True when the adjusted position could be evaluated.
     */
    bool Adjust(UV start, UV raw, Sample& next) const noexcept {
        UV           step     = raw - start;
        const double original = glm::length(step);
        if (!std::isfinite(original)) {
            return false;
        }
        if (original < kSquared) {
            return raw == glm::clamp(raw, low_, high_) && Evaluate(raw, next);
        }
        double scale = 1.;
        for (int i = 0; i < 2; ++i) {
            if (std::abs(step[i]) > limit_[i]) {
                scale = std::min(scale, limit_[i] / std::abs(step[i]));
                step[i] *= scale;
            }
        }
        const UV end = start + step, clipped = glm::clamp(end, low_, high_);
        double   fraction = 1.;
        for (int i = 0; i < 2; ++i) {
            const int side = (end[i] > high_[i]) - (end[i] < low_[i]);
            auto&     hits = next.hits_[i];
            if (side) {
                hits     = hits * side > 0 ? hits + side : side;
                fraction = std::min(
                    fraction,
                    end[i] == start[i] ? 0. : (clipped[i] - start[i]) / (end[i] - start[i]));
            } else if (raw[i] >= low_[i] + kZero && raw[i] <= high_[i] - kZero) {
                hits = 0;
            }
        }
        if (!Evaluate(clipped, next)) {
            return false;
        }
        if (fraction >= kZero && fraction <= 1. - kZero) {
            Sample scaled = next;
            if (Evaluate(start + fraction * (end - start), scaled) && scaled.score_ < next.score_) {
                next = scaled;
            }
        }
        if ((scale < 1. || end != clipped) &&
            glm::distance(start, next.uv_) / original < kSquared) {
            next.suspect_ = true;
        }
        return true;
    }

    /**
     * @brief Identifies parameter boundaries crossed by a projected tangent step.
     * @param s Current evaluation.
     * @param tolerance Signed step tolerance.
     * @return Signed side on each axis or zero in the interior.
     */
    glm::ivec2 Pushing(const Sample& s, double tolerance) const noexcept {
        const auto&  j = s.jet_;
        const double a = glm::dot(j.du_, j.du_), b = glm::dot(j.du_, j.dv_),
                     c   = glm::dot(j.dv_, j.dv_);
        const double det = a * c - b * b, f = glm::dot(j.du_, -s.gap_),
                     g = glm::dot(j.dv_, -s.gap_);
        const UV   num(f * c - g * b, a * g - b * f);
        glm::ivec2 sides(0);
        if (det == 0. || std::abs(det) < kZero * std::max(std::abs(num.x), std::abs(num.y))) {
            return sides;
        }
        const auto delta = num / det;
        for (int i = 0; i < 2; ++i) {
            if (s.uv_[i] < low_[i] + kZero && delta[i] < -tolerance) {
                sides[i] = -1;
            } else if (s.uv_[i] > high_[i] - kZero && delta[i] > tolerance) {
                sides[i] = 1;
            }
        }
        return sides;
    }

    /**
     * @brief Checks stationarity along an active boundary.
     * @param s Current evaluation.
     * @return True at an edge solution or a constrained corner.
     */
    bool OnBoundary(const Sample& s) const noexcept {
        const auto sides = Pushing(s, -kZero);
        for (int i = 0; i < 2; ++i) {
            if (!sides[1 - i]) {
                continue;
            }
            const double r = s.residual_[i];
            if (std::abs(r) < tight_) {
                return true;
            }
            if (s.uv_[i] < low_[i] + tight_) {
                return r > -tight_;
            }
            if (s.uv_[i] > high_[i] - tight_) {
                return r < tight_;
            }
        }
        return false;
    }

    /**
     * @brief Snaps a near boundary parameter only when the gap does not grow.
     * @param s Candidate to update.
     */
    void Snap(Sample& s) const noexcept {
        UV uv = s.uv_;
        for (int i = 0; i < 2; ++i) {
            if (uv[i] == low_[i] || uv[i] == high_[i]) {
                return;
            }
            if (uv[i] <= low_[i] + kLoose) {
                uv[i] = low_[i];
            } else if (uv[i] >= high_[i] - kLoose) {
                uv[i] = high_[i];
            }
        }
        Sample trial = s;
        if (uv != s.uv_ && Evaluate(uv, trial) && trial.distance_ <= s.distance_) {
            s = trial;
        }
    }

    /**
     * @brief Refines the free parameter with the iso-curve extrema equation.
     * @param s Candidate on the boundary.
     * @param axis Free parameter index.
     * @return True on convergence or repeated clipping to the same endpoint.
     */
    bool IsoMinimum(Sample& s, int axis) const noexcept {
        double scale = 1.;
        int    hits  = 0;
        for (int i = 0; i < 100; ++i) {
            auto d   = axis ? s.jet_.dv_ : s.jet_.du_;
            auto dd  = axis ? s.jet_.dvv_ : s.jet_.duu_;
            auto gap = s.gap_;
            if (i == 0) {
                while (glm::dot(d, d) > 1.e4 && std::isfinite(scale)) {
                    scale *= 10.;
                    d /= 10.;
                    dd /= 10.;
                    gap /= 10.;
                }
            } else {
                d /= scale;
                dd /= scale;
                gap /= scale;
            }
            const double speed = glm::dot(d, d), square = glm::dot(gap, gap), f = glm::dot(gap, d);
            if (!(speed >= kSquared)) {
                return false;
            }
            if (square < kSquared || f * f / (square * speed) < kSquared || std::abs(f) < kZero) {
                return true;
            }
            const double df    = speed + std::max(-.95 * speed, glm::dot(gap, dd));
            double       delta = -f / (std::abs(df) < kZero ? 1. : df);
            const double limit = .08 * (high_[axis] - low_[axis]) + kZero;
            if (std::abs(delta) > limit) {
                delta = std::copysign(.99 * limit, delta);
            }
            UV           uv  = s.uv_;
            const double raw = uv[axis] + delta;
            uv[axis]         = std::clamp(raw, low_[axis], high_[axis]);
            const int side   = (raw > high_[axis]) - (raw < low_[axis]);
            hits             = hits * side > 0 ? hits + side : side;
            if (!Evaluate(uv, s)) {
                return false;
            }
            if (std::abs(hits) > 2) {
                return true;
            }
        }
        return false;
    }

    /**
     * @brief Tests the constrained minimum and the transverse derivative.
     * @param s Candidate to refine.
     * @return True for an outward stationary point.
     */
    bool Boundary(Sample& s) const noexcept {
        auto sides = Pushing(s, -tight_);
        if (sides == glm::ivec2(0)) {
            return false;
        }
        Snap(s);
        if (sides.x && sides.y) {
            if (Pushing(s, tight_) != glm::ivec2(0)) {
                return true;
            }
            sides = {s.uv_.x < (low_.x + high_.x) * .5 ? -1 : 1, 0};
        }
        const int axis  = sides.x ? 1 : 0;
        Sample    trial = s;
        UV        uv    = s.uv_;
        uv[1 - axis]    = sides[1 - axis] < 0 ? low_[1 - axis] : high_[1 - axis];
        if (!Evaluate(uv, trial) || !IsoMinimum(trial, axis)) {
            return false;
        }
        const auto cross = axis ? trial.jet_.du_ : trial.jet_.dv_;
        if (std::abs(trial.residual_[axis]) < std::abs(s.residual_[axis])) {
            const double fixed = s.uv_[1 - axis];
            s                  = trial;
            if (fixed != s.uv_[1 - axis]) {
                uv[1 - axis] = fixed;
                uv[axis]     = s.uv_[axis];
                if (!Evaluate(uv, s)) {
                    return false;
                }
            }
        }
        return glm::dot(s.gap_, cross) * sides[1 - axis] < tight_;
    }

    /**
     * @brief Refines a bracketed dominant normality equation by secant steps.
     * @param from First end of the bracket.
     * @param to Second end and result.
     * @param axis Dominant residual.
     */
    void Bracket(const Sample& from, Sample& to, int axis) const noexcept {
        double       a = 0., b = 1., fa = from.residual_[axis], fb = to.residual_[axis];
        const double best  = std::min(std::abs(fa), std::abs(fb));
        Sample       trial = from;
        int          limit = 5;
        for (int i = 0; i < limit; ++i) {
            double t = a - fa * (b - a) / (fb - fa);
            if (!Evaluate(glm::clamp((1. - t) * from.uv_ + t * to.uv_, low_, high_), trial)) {
                return;
            }
            double value = trial.residual_[axis];
            if (std::abs(value) < 1.e-6) {
                break;
            }
            if (i >= limit - 1 && std::abs(value) >= best) {
                limit += 5;
                if (limit > 30) {
                    break;
                }
                t = (a + b) / 2.;
                if (!Evaluate((1. - t) * from.uv_ + t * to.uv_, trial)) {
                    return;
                }
                value = trial.residual_[axis];
            }
            if (value * fa < 0.) {
                b  = t;
                fb = value;
            } else {
                a  = t;
                fa = value;
            }
        }
        to = trial;
    }

    /**
     * @brief Compares bounded interpolation and extrapolation along a suspect step.
     * @param from Previous evaluation.
     * @param to Full step and selected candidate.
     */
    void Search(const Sample& from, Sample& to) const noexcept {
        for (int i = 0; i < 2; ++i) {
            const auto dominates = [i](UV r) { return std::abs(r[i]) > 10. * std::abs(r[1 - i]); };
            if (from.residual_[i] * to.residual_[i] < 0. && dominates(from.residual_) &&
                dominates(to.residual_)) {
                Bracket(from, to, i);
                return;
            }
        }
        const double initial = std::min(from.distance_, to.distance_);
        double       best = initial, t = to.distance_ < from.distance_ ? 1. : 0.;
        Sample       trial = to;
        const auto   at    = [&](double f) { return (1. - f) * from.uv_ + f * to.uv_; };
        for (double f : {.1, .2, .4, .7}) {
            if (Evaluate(at(f), trial) && trial.distance_ < best) {
                if (trial.distance_ < initial * .5) {
                    to = trial;
                    return;
                }
                best = trial.distance_;
                t    = f;
            }
        }
        if ((t == 0. && from.distance_ < to.distance_) ||
            (t == 1. && to.distance_ < from.distance_)) {
            const double f = t == 0. ? -1. : 2.;
            if (Evaluate(glm::clamp(at(f), low_, high_), trial) && trial.distance_ < best) {
                t = f;
            }
        }
        Evaluate(glm::clamp(at(t), low_, high_), to);
    }

    /**
     * @brief Selects the next accepted step in the upstream evaluation order.
     * @param from Previous iterate.
     * @param next Selected candidate.
     * @param iteration Outer iteration number.
     * @return True if the search should continue.
     */
    bool Advance(const Sample& from, Sample& next, int iteration) const noexcept {
        const auto sides = Pushing(next, tight_);
        if ((sides.x && sides.y) || ((iteration > 1 || sides.x || sides.y) && Boundary(next))) {
            return false;
        }
        Sample     normal = from;
        const bool nr     = Step(from, false, normal);
        if (nr && (normal.Converged(tight_) ||
                   (!normal.suspect_ &&
                    glm::all(glm::lessThanEqual(glm::abs(normal.uv_ - next.uv_), .5 * limit_)) &&
                    (normal.score_ <= .75 * from.score_ || normal.score_ <= kLoose)))) {
            next = normal;
            return true;
        }
        Sample     tangent = from;
        const bool plane   = Step(from, true, tangent);
        if (!plane && !nr) {
            return false;
        }
        if (plane && (tangent.Converged(tight_) ||
                      (Boundary(tangent) && tangent.distance_ <= from.distance_ &&
                       (!nr || tangent.distance_ <= normal.distance_)))) {
            next = tangent;
            return false;
        }
        if (nr && Boundary(normal) && normal.distance_ < from.distance_ + kZero &&
            (!plane || normal.distance_ < tangent.distance_ + kZero)) {
            next = normal;
            return false;
        }
        if (nr) {
            Search(from, normal);
        }
        if (plane) {
            Search(from, tangent);
        }
        next = nr && (!plane || normal.distance_ < tangent.distance_) ? normal : tangent;
        return std::abs(next.hits_.x) <= 3 && std::abs(next.hits_.y) <= 3 &&
               next.distance_ < from.distance_ && glm::distance(next.uv_, from.uv_) >= kSquared;
    }

    TensorEvaluator& patch_;
    Point            target_;
    UV               low_, high_, limit_;
    double           tight_;
};
}

/**
 * @brief Computes a bounded closest point candidate on a regular tensor.
 * @param patch Query-local evaluator.
 * @param target Point to project.
 * @param seed Starting coordinates.
 * @param low Lower bounds.
 * @param high Upper bounds.
 * @param bilinear Enables the two-pole step limit on both axes.
 * @return Local parameter pair and gap.
 */
std::optional<PointMinimum> MinimizePoint(
    TensorEvaluator& patch,
    Point            target,
    UV               seed,
    UV               low,
    UV               high,
    bool             bilinear) noexcept {
    if (!Finite(target) || !Finite(Point(seed, 0.)) || !Finite(Point(low, 0.)) ||
        !Finite(Point(high, 0.)) || glm::any(glm::greaterThan(low, high))) {
        return {};
    }
    return Projection(patch, target, low, high, bilinear).Run(seed);
}
}
