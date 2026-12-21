/**
 * @file line-solve.cc
 * @brief Adapts the SMLib bounded Newton and near-tangent minimum-distance solvers.
 * @details C++20 adaptation of NVIDIA USD BRep v1.0.1 SMLib. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "line-solve.h"

#include "vector-angle.h"

#include "solid/nurbs/homogeneous.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <numbers>

namespace XOS::TS::Solid::Detail {

namespace {
using Point               = glm::dvec3;
using Matrix              = std::array<Point, 3>;
constexpr double kZero    = 1.e-12;
constexpr double kDesired = kZero / 10.;
constexpr double kSmall   = kZero * kZero;

/**
 * @brief Measures the sum of absolute equation values used by SmLocalSolveNd.
 * @param f Equation residuals or step components.
 * @return One-norm.
 */
double Sum(Point f) noexcept {
    return std::abs(f.x) + std::abs(f.y) + std::abs(f.z);
}

/**
 * @brief Applies the scaled row pivots of SmMatrix to a fixed three-by-three system.
 * @param a Row-major Jacobian, factored locally.
 * @param rhs Negated residual.
 * @return Newton displacement or no value on a missing equation or overflow.
 */
std::optional<Point> Step(Matrix a, Point rhs) noexcept {
    Point              scale;
    std::array<int, 3> pivot;
    for (int i = 0; i < 3; ++i) {
        const auto row     = glm::abs(a[i]);
        const auto largest = std::max({row.x, row.y, row.z});
        if (!(largest >= kZero)) {
            return {};
        }
        scale[i] = 1. / largest;
    }
    for (int j = 0; j < 3; ++j) {
        double best   = 0.;
        int    chosen = j;
        for (int i = 0; i < 3; ++i) {
            for (int k = 0; k < std::min(i, j); ++k) {
                a[i][j] -= a[i][k] * a[k][j];
            }
            const double score = scale[i] * std::abs(a[i][j]);
            if (i >= j && score >= best) {
                best   = score;
                chosen = i;
            }
        }
        pivot[j] = chosen;
        if (chosen != j) {
            std::swap(a[j], a[chosen]);
            scale[chosen] = scale[j];
        }
        if (std::abs(a[j][j]) < kZero) {
            a[j][j] = a[j][j] > 0. ? kZero : -kZero;
        }
        const auto inverse = 1. / a[j][j];
        for (int i = j + 1; i < 3; ++i) {
            a[i][j] *= inverse;
        }
    }
    for (int i = 0; i < 3; ++i) {
        std::swap(rhs[i], rhs[pivot[i]]);
        for (int j = 0; j < i; ++j) {
            rhs[i] -= a[i][j] * rhs[j];
        }
    }
    for (int i = 2; i >= 0; --i) {
        for (int j = i + 1; j < 3; ++j) {
            rhs[i] -= a[i][j] * rhs[j];
        }
        rhs[i] /= a[i][i];
    }
    return Finite(rhs) ? std::optional(rhs) : std::nullopt;
}

/**
 * @brief Evaluates the regular branches of SmSurface::EvaluateNormal.
 * @param jet Position and first derivatives.
 * @return Native cross-product normal or no value at a singularity.
 */
std::optional<Point> Normal(const SurfaceJet& jet) noexcept {
    constexpr double kNormalLimit = 1.e-8;
    auto             n            = glm::cross(jet.du_, jet.dv_);
    auto             length       = glm::length(n);
    if (length > kNormalLimit) {
        return n / length;
    }
    const auto   p     = glm::abs(jet.point_);
    const double limit = 10. * kZero * (1. + std::max({p.x, p.y, p.z}));
    const double u = glm::length(jet.du_), v = glm::length(jet.dv_);
    if (u <= limit || v <= limit) {
        return {};
    }
    n      = glm::cross(jet.du_ / u, jet.dv_ / v);
    length = glm::length(n);
    if (length <= kNormalLimit) {
        return {};
    }
    return n / length;
}

/**
 * @brief Applies the angular tests of SmVector3d::IsPerpendicularTo.
 * @param a Surface normal.
 * @param b Line tangent.
 * @param degrees Angular tolerance in degrees.
 * @return True within the specified open angular interval.
 */
bool Perpendicular(Point a, Point b, double degrees) noexcept {
    const double u = glm::dot(a, a), v = glm::dot(b, b);
    if (u <= kSmall || v <= kSmall) {
        return false;
    }
    return std::abs(VectorAngle(a, b) - std::numbers::pi / 2.) <
           degrees * (std::numbers::pi / 180.);
}

/**
 * @brief Tracks the transition from intersection to distance equations near tangency.
 */
class Equations {
public:

    /**
     * @brief Sets up the line-specific SmCSIntersectENFO or SmCSNormalizeENFO equations.
     * @param problem Borrowed local limits and geometry.
     * @param normal Use unit tangents for the independent minimum-distance pass.
     */
    Equations(const LineSolve& problem, bool normal) noexcept
        : problem_(problem),
          scale_(glm::length(problem.direction_)),
          unit_(problem.direction_ / scale_),
          normal_(normal) {
    }

    /**
     * @brief Evaluates three residuals and the corresponding Jacobian.
     * @param x Current TUV triple.
     * @param f Residuals.
     * @param rows Derivatives by equation.
     * @return False for failed evaluations or singular input tangents.
     */
    bool Evaluate(Point x, Point& f, Matrix& rows) noexcept {
        ++count_;
        const bool second = normal_ || minimum_ || count_ > 10;
        const auto jet    = problem_.patch_.Evaluate(x.y, x.z, second);
        if (!jet) {
            return false;
        }
        const auto d = unit_ * scale_, u = jet->du_, v = jet->dv_;
        if (glm::dot(u, u) < kSmall || glm::dot(v, v) < kSmall) {
            return false;
        }
        const auto line    = problem_.origin_ + x.x * unit_ * scale_;
        auto       r       = jet->point_ - line;
        const auto squared = glm::dot(r, r);
        const bool retry   = minimum_ || (count_ > 10 && squared > previous_);
        if (count_ >= 10) {
            previous_ = squared;
        }
        if (normal_ || retry) {
            const auto n = Normal(*jet);
            if (!n) {
                return false;
            }
            if (normal_ || Perpendicular(*n, d, .5)) {
                minimum_     = true;
                const auto p = glm::abs(jet->point_);
                if (squared < 1000. * kZero * (1. + std::max({p.x, p.y, p.z}))) {
                    r = jet->point_ + (glm::dot(*n, r) >= 0. ? *n : -*n) - line;
                }
                const auto row = [&](int i, Point tangent, Point du, Point dv) {
                    if (normal_) {
                        const auto length = glm::length(tangent);
                        tangent /= length;
                        du = (du - tangent * glm::dot(tangent, du)) / length;
                        dv = (dv - tangent * glm::dot(tangent, dv)) / length;
                    }
                    f[i]    = glm::dot(tangent, r);
                    rows[i] = {
                        -glm::dot(tangent, d),
                        glm::dot(du, r) + glm::dot(tangent, u),
                        glm::dot(dv, r) + glm::dot(tangent, v)};
                };
                row(0, d, Point(0.), Point(0.));
                row(1, u, jet->duu_, jet->duv_);
                row(2, v, jet->duv_, jet->dvv_);
                previous_ = glm::dot(r, r);
                return Finite(f);
            }
        }
        f = r;
        for (int i = 0; i < 3; ++i) {
            rows[i] = {-d[i], u[i], v[i]};
        }
        return Finite(f);
    }

private:

    const LineSolve& problem_;
    double           scale_;
    Point            unit_;
    bool             normal_;
    bool             minimum_  = false;
    unsigned         count_    = 0;
    double           previous_ = 0.;
};

/**
 * @brief Runs bounded Newton iterations and restores the best acceptable iterate.
 * @param problem Local geometry and limits.
 * @param at Initial parameter triple.
 * @param normal Enable the unit-tangent distance equations.
 * @return A converged or sufficiently close triple.
 */
std::optional<Point> Newton(const LineSolve& problem, Point at, bool normal) noexcept {
    const auto     low = problem.low_, high = problem.high_;
    const double   acceptable = normal ? 1.e-6 : 4. * problem.tolerance_;
    const unsigned iterations = normal ? 100 : 20, limit = normal ? 5 : 6;
    Equations      equations(problem, normal);
    Point          f;
    Matrix         jacobian;
    if (!equations.Evaluate(at, f, jacobian)) {
        return {};
    }
    Point    best  = at;
    double   value = Sum(f), smallest = value;
    unsigned crossings = 0;
    for (unsigned i = 0; i < iterations && value >= kDesired; ++i) {
        const auto delta = Step(jacobian, -f);
        if (!delta) {
            break;
        }
        Point               next  = at;
        double              score = value, scale = 1.;
        std::array<bool, 3> clipped{};
        /*
         * Compare component-wise clamping with a proportional step to the first
         * bound. On a rising residual try shorter steps, then the reverse direction.
         */
        for (;;) {
            const auto move = scale * (*delta);
            if (Sum(move) < kDesired * kDesired) {
                return value < acceptable ? std::optional(at) : std::nullopt;
            }
            const auto trial = at + move;
            next             = glm::clamp(trial, low, high);
            double fraction  = 1.;
            bool   adjusted  = false;
            for (int j = 0; j < 3; ++j) {
                if (next[j] != trial[j]) {
                    if (std::abs(next[j] - trial[j]) > kZero) {
                        clipped[j] = true;
                        adjusted   = true;
                    }
                    const double diff = trial[j] - at[j];
                    if (std::abs(diff) > kZero) {
                        fraction = std::min(fraction, (next[j] - at[j]) / diff);
                    }
                }
            }
            bool valid = equations.Evaluate(next, f, jacobian);
            score      = valid ? Sum(f) : std::numeric_limits<double>::infinity();
            if (adjusted && fraction > 0. && fraction < 1. - kZero) {
                const auto bound = glm::clamp(at + fraction * move, low, high);
                Point      other;
                Matrix     derivative;
                if (equations.Evaluate(bound, other, derivative) && Sum(other) < score) {
                    next  = bound;
                    score = Sum(other);
                    f     = other;
                    /*
                     * SmLocalSolveNd retains the independently clamped Jacobian
                     * when accepting a scaled residual. Only a failed first
                     * evaluation leaves us without that matrix.
                     */
                    if (!valid) {
                        jacobian = derivative;
                    }
                    valid = true;
                }
            }
            if (!valid) {
                return {};
            }
            if (score < kDesired) {
                return next;
            }
            if (normal || score < value || value <= acceptable || std::abs(scale) <= 1.e-4) {
                break;
            }
            scale /= 10.;
            if (scale > 0. && scale < .001) {
                scale = -1.;
            }
        }
        if (i > 2 && ((score >= value && value < acceptable / 100.) ||
                      (std::abs(score - value) < value * 1.e-6 && value > acceptable / 100.))) {
            break;
        }
        if (score < smallest) {
            smallest = score;
            best     = next;
        }
        for (int j = 0; j < 3; ++j) {
            if (clipped[j] && std::abs((*delta)[j]) > .001 * (high[j] - low[j])) {
                ++crossings;
            }
        }
        if (crossings > limit || Sum(at - next) < kSmall) {
            break;
        }
        at    = next;
        value = score;
    }
    return smallest < acceptable ? std::optional(best) : std::nullopt;
}
}

/**
 * @brief Refines the line parameters and tests the final distance in model units.
 * @param seed Line parameter and UV coordinates on the local box.
 * @return A verified intersection or no value.
 */
std::optional<LineHit> LineSolve::From(Point seed) const noexcept {
    const double scale = glm::length(direction_);
    if (!(scale > kZero) || !std::isfinite(scale) || !Finite(seed)) {
        return {};
    }
    const auto x = Newton(*this, seed, false).value_or(seed);
    Point      position;
    const auto j = patch_.Evaluate(x.y, x.z, false);
    if (!j || !patch_.Position({x.y, x.z}, position)) {
        return {};
    }
    const Point unit    = direction_ / scale;
    const auto  measure = [&](Point at, Point p, bool minimum) {
        const auto point = origin_ + (minimum ? at.x * scale * unit : at.x * unit * scale);
        return LineHit{
            at.x, {at.y, at.z},
             point, glm::distance(p, point)
        };
    };
    auto       hit = measure(x, position, false);
    const auto n   = Normal(*j);
    if (n && Perpendicular(*n, unit * scale, 5.)) {
        const auto refined = Newton(*this, x, true);
        if (refined) {
            Point p;
            if (patch_.Position({refined->y, refined->z}, p)) {
                const auto   candidate = measure(*refined, p, true);
                const auto   size      = glm::abs(position);
                const double zero      = kZero * (1. + std::max({size.x, size.y, size.z}));
                if (candidate.deviation_ < hit.deviation_ || candidate.deviation_ < zero) {
                    hit = candidate;
                }
            }
        }
    }
    return hit.deviation_ < tolerance_ ? std::optional(hit) : std::nullopt;
}

/**
 * @brief Tries midpoint and near-end tangent-plane seeds in SMLib traversal order.
 * @return A verified intersection within the current leaf.
 */
std::optional<LineHit> LineSolve::Intersect() const noexcept {
    std::array<Point, 4> values;
    const auto           count = Seeds(values);
    for (unsigned i = 0; i < count; ++i) {
        if (const auto hit = From(values[i])) {
            return hit;
        }
    }
    return {};
}

/**
 * @brief Tries the three tangent plane projections and records the fallback guesses.
 * @param values Four parameter triples in query-local storage.
 * @return Active seed count.
 */
unsigned LineSolve::Seeds(std::array<Point, 4>& values) const noexcept {
    const auto center = glm::clamp(low_ + .5 * (high_ - low_), low_, high_);
    const auto j      = patch_.Evaluate(center.y, center.z, false);
    if (!j) {
        return {};
    }
    const auto   u = j->du_, v = j->dv_;
    const auto   a = glm::dot(u, u), b = glm::dot(u, v), c = glm::dot(v, v);
    const double det = a * c - b * b;
    if (!(det > kSmall)) {
        return {};
    }
    constexpr std::array<double, 3> kSeeds{.5, .1, .9};
    Point                           guess;
    for (double fraction : kSeeds) {
        const double t      = low_.x + fraction * (high_.x - low_.x);
        const auto   offset = origin_ + t * direction_ - j->point_;
        const double du = glm::dot(u, offset), dv = glm::dot(v, offset);
        guess = {t, center.y + (du * c - dv * b) / det, center.z + (a * dv - b * du) / det};
        const double slack =
            fraction == .5 ? kZero * (1. + std::max(high_.y - low_.y, high_.z - low_.z)) : 0.;
        if (guess.y >= low_.y - slack && guess.y <= high_.y + slack && guess.z >= low_.z - slack &&
            guess.z <= high_.z + slack) {
            values[0] = guess;
            return 1;
        }
    }
    values[0]      = glm::clamp(guess, low_, high_);
    unsigned count = 1;
    for (double fraction : kSeeds) {
        values[count++] = {low_.x + fraction * (high_.x - low_.x), center.y, center.z};
    }
    return count;
}

}
