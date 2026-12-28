/**
 * @file drop-origin.cc
 * @brief Finds a starting UV on an open polynomial chart.
 * @details Adapted from SmSurfPtGlobalSolver in SmSurfacePointSolve.cpp. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "drop-origin.h"
#include "solid/nurbs/homogeneous.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid::Detail {
namespace {

using UV               = glm::dvec2;
using Point            = glm::dvec3;
constexpr double kZero = 1.e-12;
constexpr double kRoot = 1.e-6;

/**
 * @brief Tests both polygon axes and the forward corner angle in native order.
 * @param net Polynomial net.
 * @param i U index.
 * @param j V index.
 * @return True when this vertex permits direct triangle interpolation.
 */
bool Regular(const Tensor& net, std::size_t i, std::size_t j) noexcept {
    const auto  w = net.basis_[0].Count(), h = net.basis_[1].Count();
    const auto* p      = net.controls_.data() + j * w + i;
    const bool  outerU = i == 0 || i + 1 == w, outerV = j == 0 || j + 1 == h;
    for (int axis = 0; axis < 2; ++axis) {
        if (axis ? outerV : outerU) {
            continue;
        }
        const auto  d = axis ? w : 1;
        const Point a(*p - *(p - d)), b(*(p + d) - *p);
        const auto  x = glm::length(a), y = glm::length(b);
        if (x < kZero || y < kZero) {
            return axis ? outerU : outerV;
        }
        if (glm::dot(a, b) / (x * y) < -.61) {
            return false;
        }
    }
    if (i + 1 == w || j + 1 == h) {
        return true;
    }
    const Point a(p[1] - *p), b(p[w] - *p);
    const auto  x = glm::length(a), y = glm::length(b);
    if (x < kZero) {
        return outerV;
    }
    if (y < kZero) {
        return outerU;
    }
    return std::abs(glm::dot(a, b) / (x * y)) <= .80;
}

/**
 * @brief Computes the two-axis stride used to check a sparse grid sample.
 * @param jet Surface geometry.
 * @param target Curve start.
 * @return Gram solution or no value for a singular solve.
 */
std::optional<UV> Stride(const SurfaceJet& jet, Point target) noexcept {
    const auto gap = target - jet.point_;
    const auto a = glm::dot(jet.du_, jet.du_), b = glm::dot(jet.du_, jet.dv_),
               c = glm::dot(jet.dv_, jet.dv_);
    const auto d = glm::dot(jet.du_, gap), e = glm::dot(jet.dv_, gap), det = a * c - b * b;
    const UV   n(d * c - e * b, a * e - b * d);
    if (det == 0. || std::abs(det) < std::abs(n.x) * kZero ||
        std::abs(det) < std::abs(n.y) * kZero) {
        return {};
    }
    return n / det;
}

/**
 * @brief Shares the bounded objective across polygon, grid and tangent refinement.
 */
class Search {
public:

    /**
     * @brief Binds one support and the domain requested by the caller.
     * @param patch Cached polynomial evaluator.
     * @param target Spatial start point.
     * @param low Domain minimum.
     * @param high Domain maximum.
     */
    Search(TensorEvaluator& patch, Point target, UV low, UV high) noexcept
        : patch_(patch), target_(target), low_(low), high_(high) {
    }

    /**
     * @brief Evaluates the distance with the position-only basis recurrence.
     * @param uv Trial parameters.
     * @return Euclidean distance or infinity on evaluation failure.
     */
    double Distance(UV uv) const noexcept {
        Point p;
        return patch_.Position(uv, p) ? glm::distance(p, target_)
                                      : std::numeric_limits<double>::infinity();
    }

    /**
     * @brief Detects suspicious control nets with the close-triangle exception.
     * @param triangle Greville interpolation on the closest triangle.
     * @param gap Distance to the triangle.
     * @return True when the polygon legs and grid must also be searched.
     */
    bool Suspicious(UV triangle, double gap) const noexcept {
        const auto& net = patch_.Net();
        const auto  w = net.basis_[0].Count(), h = net.basis_[1].Count();
        bool        suspect = false;
        for (std::size_t i = 0; i < w && !suspect; ++i) {
            for (std::size_t j = 0; j < h; ++j) {
                if (!Regular(net, i, j)) {
                    suspect = true;
                    break;
                }
            }
        }
        if (!suspect) {
            return false;
        }
        double sum = 0.;
        for (std::size_t i = 0; i < w; ++i) {
            for (std::size_t j = 0; j < h; ++j) {
                const auto* p = net.controls_.data() + j * w + i;
                if (i) {
                    sum += glm::length(Point(*p - *(p - 1)));
                }
                if (j) {
                    sum += glm::length(Point(*p - *(p - w)));
                }
            }
        }
        const double threshold = sum / double((w - 1) * h + (h - 1) * w) / 100.;
        return !(gap < threshold && Distance(triangle) < threshold);
    }

    /**
     * @brief Compares a grid vertex with one or two tangent strides.
     * @param uv Grid position.
     * @param best Current smallest distance.
     * @param guess Current winner.
     */
    void Sample(UV uv, double& best, UV& guess) const noexcept {
        const auto test = [&](UV p) {
            const auto distance = Distance(p);
            if (distance < best) {
                best  = distance;
                guess = p;
            }
        };
        test(uv);
        const auto jet = patch_.NonzeroTangents(uv);
        if (!jet) {
            return;
        }
        const auto step = Stride(*jet, target_);
        if (!step) {
            return;
        }
        const auto next = glm::clamp(uv + *step, low_, high_);
        test(next);
        const auto size = high_ - low_;
        if (glm::dot(*step, *step) > .10 * .10 * glm::dot(size, size)) {
            const auto other = patch_.NonzeroTangents(next);
            if (!other) {
                return;
            }
            const auto delta = Stride(*other, target_);
            if (delta) {
                test(glm::clamp(next + *delta, low_, high_));
            }
        }
    }

    /**
     * @brief Searches three shrinking rectangular grids.
     * @param polygon Leg-based parameter estimate.
     * @return The better of the grid and polygon guesses, favoring the polygon on ties.
     */
    UV Grid(UV polygon) const noexcept {
        const auto& axes = patch_.Net().basis_;
        int         nu = std::min(7, int(axes[0].Count())), nv = std::min(7, int(axes[1].Count()));
        auto        lo = low_, hi = high_, width = hi - lo;
        UV          guess = polygon;
        double      best  = std::numeric_limits<double>::infinity();
        for (int k = 0; k < 3; ++k) {
            for (int i = 0; i < nu; ++i) {
                const auto u = i == 0        ? lo.x
                               : i == nu - 1 ? hi.x
                                             : lo.x + double(i) / (nu - 1) * (hi.x - lo.x);
                for (int j = 0; j < nv; ++j) {
                    const auto v = j == 0        ? lo.y
                                   : j == nv - 1 ? hi.y
                                                 : lo.y + double(j) / (nv - 1) * (hi.y - lo.y);
                    Sample({u, v}, best, guess);
                }
            }
            width *= UV(1. / (nu - 1) + .01, 1. / (nv - 1) + .01);
            lo = glm::clamp(guess - width, low_, high_);
            hi = glm::clamp(guess + width, low_, high_);
            for (auto* n : {&nu, &nv}) {
                if (*n > 4) {
                    --*n;
                }
                if (*n > 2) {
                    --*n;
                }
            }
        }
        return best < Distance(polygon) ? guess : polygon;
    }

    /**
     * @brief Selects the end of a closed domain by the sign of the distance gradient.
     * @param uv Current trial parameters.
     * @param seam Confirmed closed coordinate.
     * @return False on failed differentiation.
     */
    bool CheckGuess(UV& uv, std::optional<int> seam) const noexcept {
        if (!seam) {
            return true;
        }
        const int axis = *seam;
        if (uv[axis] < low_[axis] + kZero || uv[axis] > high_[axis] - kZero) {
            const auto jet = patch_.NonzeroTangents(uv);
            if (!jet) {
                return false;
            }
            const auto slope = glm::dot(jet->point_ - target_, axis ? jet->dv_ : jet->du_);
            uv[axis]         = slope > 0. ? high_[axis] : low_[axis];
        }
        return true;
    }

    /**
     * @brief Takes up to three bounded tangent corrections with native stopping thresholds.
     * @param next Rough UV estimate.
     * @param seam Optional closed coordinate.
     * @return Refined local solver seed or no value when evaluation fails.
     */
    std::optional<UV> Refine(UV next, std::optional<int> seam) const noexcept {
        if (!CheckGuess(next, seam)) {
            return {};
        }
        const auto size = high_ - low_, limit = size * .10;
        UV         current = next;
        double     last    = std::numeric_limits<double>::infinity();
        for (int i = 0; i < 3; ++i) {
            const double value = Distance(next);
            if (!std::isfinite(value)) {
                return {};
            }
            if (value < kRoot) {
                return next;
            }
            if (value >= last) {
                return current;
            }
            last           = value;
            const auto jet = patch_.NonzeroTangents(next, glm::bvec2(true));
            if (!jet) {
                return {};
            }
            const auto& u   = jet->du_;
            const auto& v   = jet->dv_;
            const auto  gap = jet->point_ - target_;
            const auto  f = glm::dot(gap, u), g = glm::dot(gap, v);
            const auto  a = glm::dot(u, u), b = glm::dot(u, v), c = glm::dot(v, v),
                        det = a * c - b * b;
            UV          shift(-(f * c - b * g), -(a * g - f * b));
            for (int axis = 0; axis < 2; ++axis) {
                auto& d = shift[axis];
                d       = std::abs(det) <= kZero || std::abs(d) <= kZero ||
                                  std::abs(det) <= std::abs(d) * kRoot
                              ? 0.
                              : d / det;
            }
            if (std::abs(shift.x) < size.x / 1000. && std::abs(shift.y) < size.y / 1000.) {
                return next;
            }
            current = next;
            next    = glm::clamp(current + glm::clamp(shift, -limit, limit), low_, high_);
            if (!CheckGuess(next, seam)) {
                return {};
            }
        }
        return Distance(next) < last ? next : current;
    }

private:

    TensorEvaluator& patch_;
    Point            target_;
    UV               low_, high_;
};

}

std::optional<DropOrigin>
DropOrigin::Find(TensorEvaluator& patch, Point target, UV low, UV high, double tolerance) noexcept {
    return Find(patch, target, low, high, tolerance, {});
}

/**
 * @brief Finds the primary minimum before any seam duplication.
 * @param seam Optional confirmed closed coordinate.
 * @param patch Polynomial support.
 * @param target Spatial point.
 * @param low Lower parameters.
 * @param high Upper parameters.
 * @param tolerance Drop approximation tolerance.
 * @return Staged solution or no value if the candidate cannot be certified.
 */
std::optional<DropOrigin> DropOrigin::Find(
    TensorEvaluator&   patch,
    Point              target,
    UV                 low,
    UV                 high,
    double             tolerance,
    std::optional<int> seam) noexcept {
    if (seam && *seam != 0 && *seam != 1) {
        return {};
    }
    if (!patch.Polynomial() || !Finite(target) || !std::isfinite(tolerance) || tolerance <= 0.) {
        return {};
    }
    const auto& net = patch.Net();
    if (net.controls_.size() != net.basis_[0].Count() * net.basis_[1].Count()) {
        return {};
    }
    for (int axis = 0; axis < 2; ++axis) {
        const auto range = net.basis_[axis].Range();
        if (!(low[axis] >= range.x && low[axis] < high[axis] && high[axis] <= range.y)) {
            return {};
        }
    }
    const Search search(patch, target, low, high);
    double       gap;
    auto         polygon = glm::clamp(PolygonGuess(net, target, &gap), low, high);
    const auto   loose   = std::max(tolerance / 100., kZero);
    const bool   suspect = search.Suspicious(polygon, gap);
    if (suspect) {
        polygon = glm::clamp(PolygonLegGuess(patch, target, loose), low, high);
    }
    const auto rough   = suspect ? search.Grid(polygon) : polygon;
    auto       refined = search.Refine(rough, seam);
    if (!refined || !search.CheckGuess(*refined, seam)) {
        return {};
    }
    const bool bilinear = net.basis_[0].Count() == 2 && net.basis_[1].Count() == 2;
    const auto minimum  = MinimizePoint(patch, target, *refined, low, high, bilinear);
    if (!minimum) {
        return {};
    }
    const auto jet = patch.NonzeroTangents(minimum->uv_);
    if (!jet) {
        return {};
    }
    const auto delta = jet->point_ - target;
    if (glm::length(delta) > loose && std::abs(glm::dot(delta, jet->du_)) <= loose &&
        std::abs(glm::dot(delta, jet->dv_)) <= loose) {
        for (int i = 0; i < 2; ++i) {
            const auto t = minimum->uv_[i];
            if (std::abs(t - low[i]) <= kZero || std::abs(t - high[i]) <= kZero) {
                continue;
            }
            const auto dir   = i ? jet->dv_ : jet->du_;
            const auto first = glm::dot(dir, dir);
            if (first > kZero * 1000. &&
                first + glm::dot(delta, i ? jet->dvv_ : jet->duu_) < -kZero * 1000.) {
                return {};
            }
        }
    }
    return DropOrigin{polygon, rough, *refined, *minimum, suspect};
}

}
