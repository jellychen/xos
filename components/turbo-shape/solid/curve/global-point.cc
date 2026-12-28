/**
 * @file global-point.cc
 * @brief Finds the closest point through the full-domain SMLib curve search.
 * @details C++20 adaptation of NVIDIA USD BRep v1.0.1 SMLib. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "closest.h"
#include "spline-projection.h"
#include "curve-values.h"

#include "arc-projection.h"
#include "curve-partition.h"
#include "projection-box.h"
#include "solid/nurbs/homogeneous.h"
#include "solid/query/vector-angle.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <iterator>
#include <numbers>

namespace XOS::TS::Solid {

namespace {
using Point = glm::dvec3;
using Range = glm::dvec2;

/**
 * @brief SmCurve numerical zero, point tolerance and angular boundary threshold.
 */
constexpr double kZero = 1.e-12, kTolerance = 1.e-5, kAngle = 1.e-4 * std::numbers::pi / 180.;

/**
 * @brief Measures the largest absolute coordinate for relative zero tests.
 * @param p Cartesian vector.
 * @return Nonnegative coordinate scale.
 */
double LargestCoordinate(Point p) noexcept {
    return std::max({std::abs(p.x), std::abs(p.y), std::abs(p.z)});
}

/**
 * @brief Maps a normalized chord parameter to an interval with exact endpoint handling.
 * @param range Leaf limits.
 * @param fraction Normalized coordinate.
 * @return Native coordinate.
 */
double EvaluateFraction(Range range, double fraction) noexcept {
    if (fraction == 0.) {
        return range.x;
    }
    if (fraction == 1.) {
        return range.y;
    }
    return range.x + fraction * (range.y - range.x);
}

/**
 * @brief Performs the line classification and analytic drop for a single linear span.
 * @param curve Degree-one spline with two poles.
 * @param target Test point.
 * @return Verified analytic candidate or no value when a general search is needed.
 */
std::optional<CurvePoint> DropLine(const Curve& curve, Point target) noexcept {
    const auto range = curve.Space().Range();
    const auto first = curve.Point(range.x), last = curve.Point(range.y);
    const auto test = curve.Point(EvaluateFraction(range, .456789));
    if (!first || !last || !test) {
        return {};
    }
    const double zero  = kZero * (1. + LargestCoordinate(*test));
    const Point  chord = *last - *first;
    if (glm::dot(chord, chord) < zero * zero) {
        return {};
    }

    /*
     * A rational straight segment may have nonlinear speed. SmCurve::IsLine
     * checks equal spacing of ten samples before enabling SmLine.
     */
    Point       previous = *first;
    const Point expected = chord / 9.;
    for (unsigned i = 1; i < 10; ++i) {
        const auto at = curve.Jet(EvaluateFraction(range, double(i) / 9.), 1, false);
        if (!at) {
            return {};
        }
        const auto error = ((*at)[0] - previous) - expected;
        if (glm::dot(error, error) > zero * zero) {
            return {};
        }
        const auto angle = Detail::VectorAngle((*at)[1], chord);
        if (glm::dot((*at)[1], (*at)[1]) <= 1.e-24 ||
            std::min(angle, std::numbers::pi - angle) >= std::numbers::pi / 180.) {
            return {};
        }
        previous = (*at)[0];
    }

    /*
     * Keep the separate normalizations in CreateAnalyticCurve and SmLine.
     * Both conversions through the analytic interval affect rounding.
     */
    const double width = range.y - range.x, length = glm::length(chord), scale = length / width;
    const Point  origin = *first - range.x * (chord / width);
    const Point  raw = chord / length, axis = raw / glm::length(raw);
    const auto   linePoint = [&](double t) {
        const double parameter = width <= kZero ? t : range.x + ((t - range.x) / width * width);
        return origin + parameter * scale * axis;
    };
    if (glm::distance(linePoint(range.x), *first) > zero ||
        glm::distance(linePoint(range.y), *last) > zero) {
        return {};
    }
    const double projected = glm::dot(target - origin, axis) / glm::dot(axis, axis);
    const double native    = range.x + ((projected / scale - range.x) / width * width);
    const double t         = std::clamp(native, range.x, range.y);
    const double distance =
        glm::distance(t == native ? origin + projected * axis : linePoint(t), target);
    if (distance > kZero) {
        const auto local = LocalCurvePoint(curve, target, t);
        if (local && local->distance_ < distance) {
            return local;
        }
    }
    const auto point = curve.Point(t);
    if (!point || !std::isfinite(distance)) {
        return {};
    }
    return CurvePoint{*point, t, distance};
}

/**
 * @brief Tests positional and tangent continuity at a native knot or the closed seam.
 * @param curve Borrowed spline.
 * @param t Native leaf boundary.
 * @return True for at least G1 continuity.
 */
bool Smooth(const Curve& curve, double t) noexcept {
    const auto domain = curve.Space().Range();
    const bool seam   = t == domain.x || t == domain.y;
    if (seam) {
        const auto start = curve.Point(domain.x), end = curve.Point(domain.y);
        const auto middle = curve.Point(EvaluateFraction(domain, .5));
        if (!start || !end || !middle) {
            return false;
        }
        const double tol = kZero * (1. + LargestCoordinate(*start));
        if (!(glm::distance(*start, *end) < tol && glm::distance(*start, *middle) > tol)) {
            return false;
        }
    } else {
        const auto knots = curve.Space().Knots();
        if (!std::binary_search(knots.begin(), knots.end(), t)) {
            return true;
        }
    }
    const auto a = curve.Jet(seam ? domain.x : t, 3, !seam),
               b = curve.Jet(seam ? domain.y : t, 3, seam);
    if (!a || !b) {
        return false;
    }
    const auto   p = (*a)[0], q = (*b)[0], u = (*a)[1], v = (*b)[1];
    const double l = glm::length(u), r = glm::length(v);
    if (glm::distance(p, q) > kZero * (1. + std::max(LargestCoordinate(p), LargestCoordinate(q))) ||
        l < kZero * (1. + LargestCoordinate(u)) || r < kZero * (1. + LargestCoordinate(v))) {
        return false;
    }
    return Detail::VectorAngle(u / l, v / r) * (180. / std::numbers::pi) <= .5;
}

/**
 * @brief A control box and either a pair of children or an ordered Bezier leaf.
 */
struct ProjectionNode {
    /**
     * @brief Cartesian bounds for the lower-distance and traversal-order tests.
     */
    Point low_, high_;
    /**
     * @brief Native range and accumulated turning angle in degrees for a leaf.
     */
    Range  range_;
    double turn_;
    /**
     * @brief Source of left continuity when collapsed children precede this leaf.
     */
    double left_boundary_;
    /**
     * @brief Query distance to the leaf's oriented box.
     */
    double oriented_;
    /**
     * @brief Child indices in the contiguous tree. Equal indices identify a leaf.
     */
    std::size_t left_, right_;

    /**
     * @brief Computes the squared distance to the box center in SmExtent3d order.
     * @param target Test point.
     * @return Priority for the two children, smaller first.
     */
    [[nodiscard]] double Priority(Point target) const noexcept {
        const Point delta = low_ + .5 * (high_ - low_) - target;
        return glm::dot(delta, delta);
    }
};

/**
 * @brief Performs one nearest-point traversal, retaining the best single SmSolution.
 */
template<bool Rational>
class ProjectionSearch {
public:

    /**
     * @brief Borrows an immutable spline and fixes the Cartesian query.
     * @param curve Curve with positive weights.
     * @param target Finite point.
     * @param tolerance Spatial distance band.
     * @param candidates Optional ordered solutions.
     */
    ProjectionSearch(const Curve& curve, Point target, double tolerance=kTolerance,
        std::vector<CurvePoint>* candidates=nullptr) noexcept : curve_(curve), target_(target), tolerance_(tolerance), candidates_(candidates) {
    }

    /**
     * @brief Builds the adjacent-pair tree and searches nearer boxes first.
     * @return First solution sorted by distance and native parameter.
     */
    [[nodiscard]] CurveProjection Run() {
        const auto domain = curve_.Space().Range();
        const auto m      = curve_.Space().Knots().size() - 1;
        const auto append = [&](Range range, double turn, std::span<const glm::dvec4> poles) {
            const auto     box = Detail::BoundProjection(poles, range, target_);
            ProjectionNode node{box.low_, box.high_, range, turn, range.x, box.distance_, 0, 0};
            if ((nodes_.empty() ? domain.x : nodes_.back().range_.y) != range.x) {
                /*
                 * The first surviving child inherits continuity from the knot even
                 * if the preceding children of its span collapsed to a point.
                 */
                const auto knots = curve_.Space().Knots();
                node.left_boundary_ =
                    *std::prev(std::upper_bound(knots.begin(), knots.end(), range.x));
            }
            nodes_.push_back(node);
        };
        nodes_.reserve(32);
        if (!Detail::CurvePartition(15., append)
                 .Build(curve_, domain, std::min(250., 30. * double(m))) ||
            nodes_.empty()) {
            return {};
        }

        /*
         * SmCurveCache pairs neighbors at each level and promotes an odd
         * final node unchanged. Child indices stay valid when storage grows.
         */
        std::vector<std::size_t> level(nodes_.size());
        for (std::size_t i = 0; i < level.size(); ++i) {
            level[i] = i;
        }
        nodes_.reserve(2 * nodes_.size() - 1);
        while (level.size() > 1) {
            std::size_t write = 0;
            for (std::size_t i = 0; i + 1 < level.size(); i += 2) {
                const auto  left = level[i], right = level[i + 1];
                const auto& a  = nodes_[left];
                const auto& b  = nodes_[right];
                level[write++] = nodes_.size();
                nodes_.push_back(
                    {glm::min(a.low_, b.low_),
                     glm::max(a.high_, b.high_),
                     {},
                     0.,
                     0.,
                     0.,
                     left,
                     right});
            }
            if (level.size() % 2) {
                level[write++] = level.back();
            }
            level.resize(write);
        }
        Visit(nodes_[level.front()]);
        return {true, best_};
    }

private:

    /**
     * @brief Query data, contiguous node storage and current single solution.
     */
    const Curve&                curve_;
    Point                       target_;
    std::vector<ProjectionNode> nodes_;
    std::optional<CurvePoint>   best_;
    double tolerance_;
    std::vector<CurvePoint>* candidates_;
    double                      best_squared_ = 1.e20;

    /**
     * @brief Applies the by-value-with-parameter and identical-solution rules.
     * @param hit Successful local projection.
     */
    void Offer(const CurvePoint& hit) {
        const double distance = hit.distance_, square = distance * distance;
        if (square < best_squared_) {
            best_squared_ = square;
        } else if (distance > std::sqrt(best_squared_) + tolerance_) {
            return;
        }
        const auto domain=curve_.Space().Range();
        const double tol=std::max((1.+std::abs(hit.parameter_))*100.*kZero,.0001*(domain.y-domain.x));
        const auto compare=[&](const CurvePoint& stored) {
            const double gap=std::abs(distance-stored.distance_);
            if(gap<=1.e-6 && std::abs(stored.parameter_-hit.parameter_)<=tol) {
                return 0;
            }
            const bool before=gap>kZero?distance<stored.distance_:hit.parameter_<stored.parameter_;
            return before?-1:1;
        };
        if(candidates_) {
            auto& list=*candidates_;
            auto it=list.begin();
            for(;it!=list.end();++it) {
                const auto order=compare(*it);
                if(!order) {
                    if(distance<it->distance_) {
                        *it=hit;
                    }
                    best_=list.front();
                    return;
                }
                if(order<0) {
                    break;
                }
            }
            list.insert(it,hit);
            while(list.size()>1 && std::abs(list.front().distance_-list.back().distance_)>tolerance_) {
                list.pop_back();
            }
            best_=list.front();
            return;
        }
        if(best_) {
            const auto order=compare(*best_);
            if(order>0 || (!order && distance>=best_->distance_)) {
                return;
            }
        }
        best_ = hit;
    }

    /**
     * @brief Rejects boxes outside the current distance bound, then visits the nearer center.
     * @param node Borrowed node in the completed tree.
     */
    void Visit(const ProjectionNode& node) {
        const auto   offset = glm::clamp(target_, node.low_, node.high_) - target_;
        const double lower  = glm::dot(offset, offset);
        if (lower > best_squared_ && std::sqrt(lower) - tolerance_ > std::sqrt(best_squared_)) {
            return;
        }
        if (node.left_ == node.right_) {
            const double distance = std::max(0., node.oriented_ - tolerance_);
            if (distance * distance <= best_squared_) {
                SearchLeaf(node);
            }
            return;
        }
        auto a = node.left_, b = node.right_;
        if (nodes_[b].Priority(target_) < nodes_[a].Priority(target_)) {
            std::swap(a, b);
        }
        Visit(nodes_[a]);
        Visit(nodes_[b]);
    }

    /**
     * @brief Tests the chord seed, midpoint and both endpoints of one leaf.
     * @param node Current Bezier interval.
     */
    void SearchLeaf(const ProjectionNode& node) {
        const auto range = node.range_;
        const auto jet=[&](double t){
            return Detail::CurveDerivatives<Point>(curve_.Space(),curve_.Controls(),t,1,true,Rational);
        };
        const auto start=jet(range.x),end=jet(range.y);
        if (!start || !end) {
            return;
        }
        const auto   a = (*start)[0], b = (*end)[0], axis = b - a;
        const double square = glm::dot(axis, axis);
        if (square < 1.e-24) {
            const auto p = Detail::CurvePoint<Point>(curve_.Space(),curve_.Controls(),range.x,false,Rational);
            if (p) {
                Offer({*p, range.x, glm::distance(b, target_)});
            }
            return;
        }
        const double left = node.left_boundary_;
        const bool   first =
            (left == range.x || left != curve_.Space().Range().x) && Smooth(curve_, left);
        const bool   last     = Smooth(curve_, range.y);
        const double raw      = glm::dot(target_ - a, axis) / square;
        const double fraction = std::clamp(raw, 0., 1.);
        if (raw != fraction && first && last && node.turn_ < 90.) {
            const auto gap = target_ - (a + axis * fraction);
            if (glm::dot(gap, gap) >= 1.e-24) {
                const double angle =
                    std::abs(Detail::VectorAngle(gap, axis) * 180. / std::numbers::pi - 90.);
                if (angle * .99 - kZero > node.turn_ && glm::distance(target_, a) >= tolerance_ &&
                    glm::distance(target_, b) >= tolerance_) {
                    return;
                }
            }
        }

        /*
         * Coincident guesses are held until the entire interval has been
         * inspected. Three matching guesses can represent a constant gap.
         */
        std::array<CurvePoint, 4> pending;
        unsigned                  count = 0;
        std::optional<CurvePoint> previous;
        double                    initial = 0.;
        const std::array          guesses{fraction, .5, 0., 1.};
        for (unsigned i = 0; i < guesses.size(); ++i) {
            if (i && std::abs(guesses[i] - fraction) <= 1.e-6) {
                continue;
            }
            const double guess = EvaluateFraction(range, guesses[i]);
            const auto   hit =
                Rational?LocalCurvePoint(curve_, target_, guess, CurveExtremumMode::Minimum, range):Detail::LocalPolynomialPoint(curve_,target_,guess,range);
            if (!hit) {
                if (!i) {
                    return;
                }
                continue;
            }
            const double t = hit->parameter_, d = hit->distance_;
            if (previous && std::abs(previous->distance_ - d) <= kZero &&
                std::abs(previous->parameter_ - t) <= kZero) {
                continue;
            }
            previous = hit;
            if (!i) {
                initial = d;
            }

            /*
             * A smooth internal boundary only contributes an outward
             * solution if its gap is perpendicular to the tangent.
             */
            const bool atEnd = last && std::abs(t - range.y) <= kZero;
            if (d > 100. * kZero && (atEnd || (first && std::abs(t - range.x) <= kZero))) {
                const auto gap     = target_ - (atEnd ? b : a);
                const auto tangent = atEnd ? (*end)[1] : -(*start)[1];
                if (glm::dot(tangent, gap) > 0. &&
                    std::abs(Detail::VectorAngle(tangent, gap) - std::numbers::pi / 2.) > kAngle) {
                    continue;
                }
            }
            if (std::abs(t - guess) <= kZero && std::abs(d - initial) <= kZero) {
                pending[count++] = *hit;
            } else {
                Offer(*hit);
            }
        }
        if (count < 3) {
            for (unsigned i = 0; i < count; ++i) {
                Offer(pending[i]);
            }
        } else {
            const CurvePoint* low  = nullptr;
            bool              high = false;
            unsigned          ends = 0;
            for (unsigned i = 0; i < count; ++i) {
                if (std::abs(pending[i].parameter_ - range.x) <= kZero) {
                    low = &pending[i];
                    ++ends;
                }
                if (std::abs(pending[i].parameter_ - range.y) <= kZero) {
                    high = true;
                    ++ends;
                }
            }
            if (low && high && ends == 2) {
                Offer(*low);
            }
        }
    }
};
}

CurveProjection Detail::ProjectPolynomialPoint(const Curve& curve,glm::dvec3 target,double tolerance,
    std::vector<XOS::TS::Solid::CurvePoint>* candidates) {
    if(candidates) {
        candidates->clear();
    }
    if(!Finite(target) || !(tolerance>0.) || !std::isfinite(tolerance) ||
        std::ranges::any_of(curve.Controls(),[](const auto& p){return p.w!=1.;})) {
        return {};
    }
    return ProjectionSearch<false>(curve,target,tolerance,candidates).Run();
}

/**
 * @brief Projects onto a full spline interval with the single-solution SmCurve drop rules.
 * @param curve Continuous positive-weight spline.
 * @param target Cartesian test point.
 * @return Closest candidate or no value for invalid data or failed projection.
 */
CurveProjection ProjectCurvePoint(const Curve& curve, glm::dvec3 target) {
    if (!Detail::Finite(target) ||
        std::ranges::any_of(curve.Controls(), [](const auto& h) { return !(h.w > 0.); })) {
        return {};
    }
    if (curve.Controls().size() == 2) {
        if (const auto analytic = DropLine(curve, target)) {
            return {true, analytic};
        }
    }
    if (curve.Space().Degree() == 2) {
        if (const auto analytic = Detail::DropArc(curve, target)) {
            return {true, analytic};
        }
    }
    return ProjectionSearch<true>(curve, target).Run();
}

/**
 * @brief Returns the closest candidate for callers who only require a point.
 * @param curve Continuous positive-weight spline.
 * @param target Cartesian test point.
 * @return Best candidate or no value.
 */
std::optional<CurvePoint> ClosestPoint(const Curve& curve, glm::dvec3 target) {
    return ProjectCurvePoint(curve, target).point_;
}
}
