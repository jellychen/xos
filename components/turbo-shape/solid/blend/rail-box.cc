/**
 * @file rail-box.cc
 * @brief Constructs the bounding sections of two cylindrical box fillets.
 * @details Adapted from NVIDIA USD BRep SmFilletSolver, SmConstantRadiusFS and SmMath. See
 * solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "rail-box.h"
#include "rail-plane.h"

#include "solid/nurbs/solve-small.h"

#include <algorithm>
#include <cmath>

namespace XOS::TS::Solid::Detail {
namespace {

using Vec     = glm::dvec3;
using UV      = glm::dvec2;
using Charts  = std::array<RailPlane, 2>;
using Contact = std::array<UV, 2>;
using Row     = std::array<double, 5>;

/**
 * @brief Identifies one full box edge from an exact midpoint.
 * @param size Positive stock dimensions.
 * @param pick Midpoint in the stock frame.
 * @return Generator coordinate, or minus one for a non-edge.
 */
[[nodiscard]] int Generator(Vec size, Vec pick) noexcept {
    int axis = -1;
    for (int i = 0; i < 3; ++i) {
        if (pick[i] == 0. || pick[i] == size[i]) {
            continue;
        }
        if (axis >= 0 || pick[i] != .5 * size[i]) {
            return -1;
        }
        axis = i;
    }
    return axis;
}

/**
 * @brief Applies the decimal noise filter before ordering the rail contacts.
 * @param x One solved parameter.
 * @return Parameter after the four native rounding tests.
 */
[[nodiscard]] double Clean(double x) noexcept {
    double rounded  = std::floor(x);
    double fraction = x - rounded, scale = 1., tolerance = 1.e-12 * (1. + std::abs(x));
    for (int i = 0; i < 4; ++i) {
        if (1. - fraction < tolerance) {
            return rounded + scale;
        }
        if (fraction < tolerance) {
            return rounded;
        }
        scale *= .1;
        fraction *= 10.;
        tolerance *= 10.;
        const double digit = std::floor(fraction);
        fraction -= digit;
        rounded += scale * digit;
    }
    return x;
}

/**
 * @brief Tests the two trim equations and three offset equations in their own units.
 * @param trim Trim point at the current curve parameter.
 * @param error Residual of the two trim equations.
 * @param point Position of offset surface zero.
 * @param gap Difference between offset surfaces zero and one.
 * @return True when every residual meets the scaled conversion tolerance.
 */
[[nodiscard]] bool Converged(UV trim, UV error, Vec point, Vec gap) noexcept {
    constexpr double kConversion = 1.e-12 / 10.;
    const double     uv = kConversion * (1. + std::max(std::abs(trim.x), std::abs(trim.y)));
    const double     xyz =
        kConversion * (1. + std::max({std::abs(point.x), std::abs(point.y), std::abs(point.z)}));
    return std::abs(error.x) < uv && std::abs(error.y) < uv && std::abs(gap.x) < xyz &&
           std::abs(gap.y) < xyz && std::abs(gap.z) < xyz;
}

/**
 * @brief Stores the oriented supports and their two extreme contacts for a single generator.
 */
struct Span {
    /**
     * @brief Stock dimensions and midpoint of the entire picked edge.
     */
    Vec size_, pick_;

    /**
     * @brief Inward offset shared by both charts.
     */
    double radius_;

    /**
     * @brief Generator index, common end and support bearing the side trim at that end.
     */
    int axis_, joint_, side_;

    /**
     * @brief Independent caches for the side trims and the rail crossing.
     */
    Charts trims_, crossing_;

    /**
     * @brief Contacts indexed by originating support and generator end.
     */
    std::array<std::array<Contact, 2>, 2> hits_{};

    /**
     * @brief Orients both faces using the picked edge and its neighboring generator.
     * @param size Stock dimensions.
     * @param pick Edge midpoint.
     * @param axis Generator axis.
     * @param radius Inward offset.
     * @param mate Midpoint of the other generator.
     * @param other Axis of the other generator.
     */
    Span(Vec size, Vec pick, int axis, double radius, Vec mate, int other) noexcept
        : size_(size),
          pick_(pick),
          radius_(radius),
          axis_(axis),
          joint_(mate[axis] != 0.),
          side_(0),
          trims_{RailPlane(size, pick, (axis + 2) % 3), RailPlane(size, pick, (axis + 1) % 3)},
          crossing_(trims_) {
        if ((trims_[0].origin_ == 0.) != (trims_[1].origin_ == 0.)) {
            std::swap(trims_[0], trims_[1]);
        }
        side_     = other == trims_[1].axis_;
        crossing_ = trims_;
    }

    /**
     * @brief Projects an offset point through the edge onto the opposite offset plane.
     * @param charts Current solver's pair of extension caches.
     * @param h Support already carrying the first UV.
     * @param q First UV.
     * @return Second UV after the point solver, absent on failed evaluation.
     */
    [[nodiscard]] std::optional<UV> Load(Charts& charts, int h, UV q) const noexcept {
        auto&      first = charts[h];
        auto&      other = charts[1 - h];
        const auto jet   = first.Evaluate(q, radius_);
        if (!jet) {
            return {};
        }
        const auto   x       = jet->point_;
        const double length  = size_[axis_];
        const double t       = std::clamp(x[axis_] / length * length, 0., length);
        const UV     initial = other.Trim(axis_, first.origin_, t).first;
        return other.Project(x, initial, radius_);
    }

    /**
     * @brief Solves a trim parameter together with two offset-surface UV pairs.
     * @param end Zero for the low end and one for the high end.
     * @param h Support containing the side trim.
     * @param seed Radius used to initialize this side, shared for both picks at the corner.
     * @return Whether all five residuals converged inside the trim span.
     */
    [[nodiscard]] bool Intersect(int end, int h, double seed) noexcept {
        auto&        first  = trims_[h];
        auto&        other  = trims_[1 - h];
        const int    along  = other.axis_;
        const double length = size_[along], fixed = end * size_[axis_];
        double       t       = length * (pick_[along] != 0. ? 1. - seed / length : seed / length);
        UV           v       = first.Trim(along, fixed, t).first;
        const auto   initial = Load(trims_, h, v);
        if (!initial) {
            return false;
        }
        UV w = *initial;

        for (int step = 0; step < 30; ++step) {
            const auto [position, slope] = first.Trim(along, fixed, t);
            const auto f                 = first.Evaluate(v, radius_);
            const auto g                 = other.Evaluate(w, radius_);
            if (!f || !g) {
                return false;
            }
            const Vec gap   = h ? g->point_ - f->point_ : f->point_ - g->point_;
            const UV  error = position - v;
            if (Converged(position, error, h ? g->point_ : f->point_, gap)) {
                hits_[h][end] = h ? Contact{w, v} : Contact{v, w};
                return true;
            }

            std::array<Row, 5> jacobian{};
            jacobian[0]       = {slope.x, -1., 0., 0., 0.};
            jacobian[1]       = {slope.y, 0., -1., 0., 0.};
            const double sign = h ? -1. : 1.;
            for (int i = 0; i < 3; ++i) {
                jacobian[i + 2] = {
                    0., sign * f->du_[i], sign * f->dv_[i], -sign * g->du_[i], -sign * g->dv_[i]};
            }
            const Row  rhs{-error.x, -error.y, -gap.x, -gap.y, -gap.z};
            const auto update = SolveRows<Row, 5>(jacobian, rhs);
            if (!update) {
                return false;
            }
            t += (*update)[0];
            v += UV((*update)[1], (*update)[2]);
            w += UV((*update)[3], (*update)[4]);
            if (!(t > 0. && t < length)) {
                return false;
            }
        }
        return false;
    }

    /**
     * @brief Visits both side trims at the end away from the shared vertex.
     * @return Whether both trim intersections converged in native edge-use order.
     */
    [[nodiscard]] bool Opposite() noexcept {
        const int end = 1 - joint_;
        return Intersect(end, 1 - end, radius_) && Intersect(end, end, radius_);
    }

    /**
     * @brief Evaluates the initial crossing parameter on the common face.
     * @return UV two radii along the oriented generator from the corner.
     */
    [[nodiscard]] UV Crossing() const noexcept {
        const double length = size_[axis_];
        const double t = (joint_ ? length : 0.) + length * ((joint_ ? -2. : 2.) * radius_ / length);
        return crossing_[1 - side_].Trim(axis_, crossing_[side_].origin_, t).first;
    }

    /**
     * @brief Evaluates centers before the two sets of zero-offset contacts.
     * @param out Destination for this generator.
     * @return Whether all positions are finite and the generator has positive length.
     */
    [[nodiscard]] bool Finish(RailBox& out) noexcept {
        std::array<Contact, 4> ordered{};
        std::array<double, 4>  parameters{};
        const double           tolerance = 1.e-6 * (size_[axis_] + 1.);
        const int              along     = crossing_[0].u_ == axis_ ? 0 : 1;
        int                    count     = 0;
        /* The same-orientation hits prepend, the opposite ones append. */
        for (Contact hit : {hits_[1][0], hits_[0][0], hits_[0][1], hits_[1][1]}) {
            for (auto& q : hit) {
                q = UV(Clean(q.x), Clean(q.y));
            }
            const double t     = hit[0][along];
            int          index = 0;
            while (index < count && t - parameters[index] >= tolerance) {
                ++index;
            }
            if (index < count && std::abs(t - parameters[index]) < tolerance) {
                continue;
            }
            for (int j = count; j > index; --j) {
                parameters[j] = parameters[j - 1];
                ordered[j]    = ordered[j - 1];
            }
            parameters[index] = t;
            ordered[index]    = hit;
            ++count;
        }
        if (count < 2) {
            return false;
        }
        const std::array<Contact, 2> ends{ordered[0], ordered[count - 1]};
        for (int i = 0; i < 3; ++i) {
            const int h      = i == 2;
            auto&     points = i == 0 ? out.centers_ : i == 1 ? out.first_ : out.second_;
            for (int end = 0; end < 2; ++end) {
                const auto jet = crossing_[h].Evaluate(ends[end][h], i == 0 ? radius_ : 0.);
                if (!jet || glm::any(glm::isnan(jet->point_)) ||
                    glm::any(glm::isinf(jet->point_))) {
                    return false;
                }
                points[end] = jet->point_;
            }
            if (!(points[0][axis_] < points[1][axis_])) {
                return false;
            }
        }
        return true;
    }
};

/**
 * @brief Solves both offsets simultaneously in the shared chart and the two side charts.
 * @param first First generator in pick order.
 * @param second Second generator in pick order.
 * @return Whether both sets of offset residuals converged.
 */
[[nodiscard]] bool IntersectRails(Span& first, Span& second) noexcept {
    using Equation = std::array<double, 6>;
    const std::array<Span*, 2> spans{&first, &second};
    const UV                   common = (first.Crossing() + second.Crossing()) * .5;
    const auto                 a      = first.Load(first.crossing_, 1 - first.side_, common);
    const auto                 b      = second.Load(second.crossing_, 1 - second.side_, common);
    if (!a || !b) {
        return false;
    }
    std::array<UV, 3> uv{common, *a, *b};

    for (int step = 0; step < 30; ++step) {
        std::array<Equation, 6> jacobian{};
        Equation                rhs{};
        bool                    solved = true;
        for (int i = 0; i < 2; ++i) {
            Span&      span = *spans[i];
            const int  h    = 1 - span.side_;
            const auto f    = span.crossing_[h].Evaluate(uv[0], span.radius_);
            const auto g    = span.crossing_[1 - h].Evaluate(uv[i + 1], span.radius_);
            if (!f || !g) {
                return false;
            }
            const Vec gap = h ? g->point_ - f->point_ : f->point_ - g->point_;
            if (!Converged(UV(0.), UV(0.), h ? g->point_ : f->point_, gap)) {
                solved = false;
            }
            const double sign = h ? -1. : 1.;
            for (int j = 0; j < 3; ++j) {
                const int row            = 3 * i + j;
                jacobian[row][0]         = sign * f->du_[j];
                jacobian[row][1]         = sign * f->dv_[j];
                jacobian[row][2 + 2 * i] = -sign * g->du_[j];
                jacobian[row][3 + 2 * i] = -sign * g->dv_[j];
                rhs[row]                 = -gap[j];
            }
        }
        if (solved) {
            for (int i = 0; i < 2; ++i) {
                Span&     span = *spans[i];
                const int h    = 1 - span.side_;
                auto&     hit  = span.hits_[h][span.joint_];
                hit[h]         = uv[0];
                hit[1 - h]     = uv[i + 1];
            }
            return true;
        }
        const auto update = SolveRows<Equation, 6>(jacobian, rhs);
        if (!update) {
            return false;
        }
        for (int i = 0; i < 3; ++i) {
            uv[i] += UV((*update)[2 * i], (*update)[2 * i + 1]);
        }
    }
    return false;
}

}

std::optional<std::array<RailBox, 2>> RailBox::Solve(
    Vec                          size,
    const std::array<Vec, 2>&    picks,
    const std::array<double, 2>& radii) noexcept {
    if (!(size.x > 0. && size.y > 0. && size.z > 0.) || glm::any(glm::isinf(size))) {
        return {};
    }
    const double limit = std::min({size.x, size.y, size.z});
    if (!(radii[0] > 0. && radii[0] < limit && radii[1] > 0. && radii[1] < limit) ||
        radii[0] == radii[1]) {
        return {};
    }
    const int a = Generator(size, picks[0]), b = Generator(size, picks[1]);
    if (a < 0 || b < 0 || a == b || picks[0][3 - a - b] != picks[1][3 - a - b]) {
        return {};
    }
    Span first(size, picks[0], a, radii[0], picks[1], b);
    Span second(size, picks[1], b, radii[1], picks[0], a);
    if ((first.joint_ && !first.Opposite()) ||
        !first.Intersect(first.joint_, first.side_, radii[0]) ||
        !second.Intersect(second.joint_, second.side_, radii[0])) {
        return {};
    }

    if (!IntersectRails(first, second) || (!first.joint_ && !first.Opposite()) ||
        !second.Opposite()) {
        return {};
    }

    std::array<RailBox, 2> result;
    if (!first.Finish(result[0]) || !second.Finish(result[1])) {
        return {};
    }
    return result;
}

}
