/**
 * @file rim-trace.cc
 * @brief Marches a constant-radius cylinder and plane intersection for linear end blends.
 * @details Adapted from NVIDIA SMLib TraceCurve, StepSolve and FlushCurve. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "rim-trace.h"

#include "linear-blend.h"
#include "rim-face.h"
#include "solid/nurbs/homogeneous.h"
#include "solid/query/vector-angle.h"
#include "solid/surface/cylinder.h"
#include "solid/topo/round-profile.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
#include <utility>
#include <vector>

namespace XOS::TS::Solid {
namespace {
using Pair = glm::dvec2;

/**
 * @brief SMLib default angular limit, approximation tolerance and bounded output size.
 */
constexpr double      kAngle       = 20. * std::numbers::pi / 180.;
constexpr double      kTolerance   = 4. * 1.e-5;
constexpr std::size_t kMaxStations = (Basis::MaxKnots() - 2) / 3;

/**
 * @brief One step on the center circle in local cylindrical coordinates.
 */
struct Sample {
    /**
     * @brief Accumulated march parameter, quarter coordinate and angular speed per quarter.
     */
    double t_, u_, speed_;

    /**
     * @brief Unit radial vector and positive unit tangent.
     */
    Pair ray_, tangent_;
};

/**
 * @brief Evaluates the rational quadratic quadrant with the seam unwrapped across a full turn.
 * @param t Intersection parameter.
 * @param u Cylinder coordinate in units of one rational quarter.
 * @return Radial frame and derivative for the current step.
 */
Sample At(double t, double u) {
    const auto   sector = std::floor(u);
    const double b = u - sector, a = 1. - b;
    const double cross  = std::numbers::sqrt2 * a * b;
    const double weight = a * a + cross + b * b;
    Pair         p{(a * a + cross) / weight, (b * b + cross) / weight};
    switch (static_cast<int>(sector) & 3) {
    case 1: p = {-p.y, p.x}; break;
    case 2: p = -p; break;
    case 3: p = {p.y, -p.x}; break;
    }
    return {
        t, u, std::numbers::sqrt2 / weight, p, {-p.y, p.x}
    };
}

/**
 * @brief Solves the moving normal-plane constraint for the two offset supports.
 * @details The plane fixes Z and its remaining two coordinates are the cylinder's X and Y.
 * Eliminating these three linear equations leaves one Newton update in longitude.
 * @param radius Center circle radius.
 * @param t Trace parameter assigned on success.
 * @param u Predicted longitude.
 * @param normal Unit section plane normal.
 * @param level Signed plane constant.
 * @return Corrected sample or no value on a singular or diverging step.
 */
std::optional<Sample> Correct(double radius, double t, double u, Pair normal, double level) {
    for (unsigned i = 0; i < 30; ++i) {
        if (!(u >= 0. && u <= 5.)) {
            return {};
        }
        const auto   point    = At(t, u);
        const double residual = glm::dot(normal, radius * point.ray_) - level;
        if (std::abs(residual) < 1.e-13 * (1. + radius)) {
            return point;
        }
        const double slope = glm::dot(normal, radius * point.speed_ * point.tangent_);
        if (!(slope > 0.)) {
            return {};
        }
        u -= residual / slope;
    }
    return {};
}

/**
 * @brief Evaluates the same endpoint Hermite polynomial in parameter and model space.
 * @param a Start position.
 * @param da Start derivative with respect to the local span.
 * @param b End position.
 * @param db End derivative with respect to the local span.
 * @param t Local fraction.
 * @return Interpolated position.
 */
template <class T>
T Hermite(T a, T da, T b, T db, double t) {
    const auto c = -3. * a - 2. * da + 3. * b - db;
    const auto d = 2. * a + da - 2. * b + db;
    return a + t * (da + t * (c + t * d));
}

/**
 * @brief Compares the mapped UV curve and the spatial rail at the five original probes.
 * @details An affine cap maps the two Hermite polynomials identically.
 * @param a Last accepted point.
 * @param b Predicted point.
 * @param radius Original wall radius.
 * @param fraction Step divided by center radius.
 * @return Maximum deviation, or infinity when a probe fails.
 */
double Deviation(const Sample& a, const Sample& b, double radius, double fraction) {
    double peak = 0.;
    for (const double t : {.5, .17, .83, .33, .67}) {
        const auto u       = Hermite(a.u_, fraction / a.speed_, b.u_, fraction / b.speed_, t);
        const Pair mapped  = radius * At(0., u).ray_;
        const Pair spatial = Hermite(
            radius * a.ray_,
            (radius * fraction) * a.tangent_,
            radius * b.ray_,
            (radius * fraction) * b.tangent_,
            t);
        const Pair   gap     = mapped - spatial;
        const double squared = glm::dot(gap, gap);
        if (!(squared <= kTolerance * kTolerance)) {
            return std::numeric_limits<double>::infinity();
        }
        peak = std::max(peak, squared);
    }
    return std::sqrt(peak);
}

/**
 * @brief Advances at fixed tangent-plane distance, testing both angular and spatial deviation.
 * @param a Current station.
 * @param radius Original support radius.
 * @param center Offset intersection radius.
 * @param step Requested advance.
 * @param grow Set when the span qualifies for step growth.
 * @return Accepted sample including seam clipping, or no sample for a rejected trial.
 */
std::optional<Sample>
Advance(const Sample& a, double radius, double center, double step, bool& grow) {
    const double fraction = step / center;
    const auto   origin   = center * a.ray_ + step * a.tangent_;
    auto         b        = Correct(
        center, a.t_ + step, a.u_ + fraction / a.speed_, a.tangent_, glm::dot(origin, a.tangent_));
    if (!b || !(b->u_ > a.u_ && b->t_ > a.t_)) {
        return {};
    }
    const double angle = Detail::VectorAngle({a.tangent_, 0.}, {b->tangent_, 0.});
    if (!(angle <= kAngle)) {
        return {};
    }
    const double deviation = Deviation(a, *b, radius, fraction);
    if (!(deviation <= kTolerance)) {
        return {};
    }
    grow = deviation < kTolerance / 8. && angle < kAngle / 4.;
    if (b->u_ >= 4.) {
        const double distance = glm::distance(center * a.ray_, center * b->ray_);
        const double last     = glm::distance(center * a.ray_, Pair(center, 0.));
        if (!(distance > 0. && std::isfinite(distance))) {
            return {};
        }
        b = At(a.t_ + last / distance * (b->t_ - a.t_), 4.);
    }
    return b;
}

/**
 * @brief Traces one full turn with the grow, retry and last-successful-step rules.
 * @param radius Original wall radius.
 * @param center Radius of the offset intersection.
 * @param samples Output stations including both seam endpoints.
 * @return True after reaching the seam without a stalled or unbounded march.
 */
bool March(double radius, double center, std::vector<Sample>& samples) {
    double step = 100. * kTolerance;
    samples.push_back(At(0., 0.));
    while (samples.size() < kMaxStations) {
        const auto& a    = samples.back();
        bool        grow = false, reduced = false;
        auto        b = Advance(a, radius, center, step, grow);
        while (!b) {
            step /= 1.5;
            if (step < 1.e-10) {
                return false;
            }
            reduced = true;
            b       = Advance(a, radius, center, step, grow);
        }
        if (!reduced && grow) {
            while (b->u_ < 4.) {
                step *= 1.5;
                auto trial = Advance(a, radius, center, step, grow);
                if (!trial) {
                    step /= 1.5;
                    b = Advance(a, radius, center, step, grow);
                    if (!b) {
                        return false;
                    }
                    break;
                }
                b = trial;
            }
        }
        samples.push_back(*b);
        if (b->u_ == 4.) {
            return true;
        }
    }
    return false;
}

/**
 * @brief Consolidates a short last interval and bisects spans with excessive adjacent ratios.
 * @param samples Ordered trace including the terminal seam.
 * @param center Intersection radius.
 * @return False on a failed midpoint solve or excessive subdivision.
 */
bool Balance(std::vector<Sample>& samples, double center) {
    const auto n = samples.size();
    if (n > 2 &&
        (samples[n - 2].t_ - samples[n - 3].t_) / (samples[n - 1].t_ - samples[n - 2].t_) > 10.) {
        samples[n - 2] = samples.back();
        samples.pop_back();
    }
    const auto          limit = std::min(kMaxStations, 3 * samples.size());
    std::vector<Sample> next;
    next.reserve(samples.size() * 2);
    while (samples.size() <= limit) {
        next.clear();
        next.push_back(samples.front());
        for (std::size_t i = 1; i < samples.size(); ++i) {
            const auto&  a     = samples[i - 1];
            const auto&  b     = samples[i];
            const double width = b.t_ - a.t_;
            if ((next.size() > 1 && width / (a.t_ - next[next.size() - 2].t_) > 2.8) ||
                (i + 1 < samples.size() && width / (samples[i + 1].t_ - b.t_) > 2.8)) {
                const auto normal = glm::normalize(.5 * a.tangent_ + .5 * b.tangent_);
                const auto origin = (.5 * center) * a.ray_ + (.5 * center) * b.ray_;
                const auto mid    = Correct(
                    center,
                    .5 * a.t_ + .5 * b.t_,
                    .5 * a.u_ + .5 * b.u_,
                    normal,
                    glm::dot(origin, normal));
                if (!mid) {
                    return false;
                }
                next.push_back(*mid);
            }
            next.push_back(b);
        }
        if (next.size() == samples.size()) {
            return true;
        }
        samples.swap(next);
    }
    return false;
}

/**
 * @brief Lifts the corrected cylinder and cap contacts in native surface order.
 * @param radius Cylinder radius.
 * @param height Stock length.
 * @param setback Equal distance taken from both faces.
 * @param upper Selects the upper cap.
 * @param frame Placement at axial zero.
 * @param samples Receives the accepted contact stations in increasing parameter order.
 * @return Untrimmed ruled chamfer sheet or failure.
 */
Surface TraceSheet(
    double               radius,
    double               height,
    double               setback,
    bool                 upper,
    const PlaneForm&     frame,
    std::vector<Sample>& samples) {
    if (!(setback > 0. && setback < radius && setback < height && std::isfinite(radius) &&
          std::isfinite(height) && std::abs(glm::length(frame.du_) - 1.) < 1.e-12 &&
          std::abs(glm::length(frame.dv_) - 1.) < 1.e-12 &&
          std::abs(glm::dot(frame.du_, frame.dv_)) < 1.e-12) ||
        !Detail::Finite(frame.origin_)) {
        return {};
    }
    const double center = radius - setback;
    samples.reserve(96);
    if (!March(radius, center, samples) || !Balance(samples, center)) {
        return {};
    }
    const auto               axis = glm::cross(frame.du_, frame.dv_);
    const auto               cap  = frame.origin_ + (upper ? height : 0.) * axis;
    const auto               wall = cap + (upper ? -setback : setback) * axis;
    std::vector<RailStation> stations;
    stations.reserve(samples.size());
    for (const auto& sample : samples) {
        const auto ray            = sample.ray_.x * frame.du_ + sample.ray_.y * frame.dv_;
        const auto tangent        = sample.tangent_.x * frame.du_ + sample.tangent_.y * frame.dv_;
        auto&      row            = stations.emplace_back();
        row.parameter_            = sample.t_;
        row.sides_[upper ? 0 : 1] = {
            wall + radius * ray,
            (radius * sample.speed_) * tangent,
            axis,
            {1. / (center * sample.speed_), 0.}
        };
        row.sides_[upper ? 1 : 0] = {cap + center * ray, frame.du_, frame.dv_, sample.tangent_};
    }
    return LinearBlendSurface(stations);
}

/**
 * @brief Expresses the four rational quarters in native cylinder length units.
 * @param frame Stock base.
 * @param radius Cylinder radius.
 * @param height Axial length.
 * @param quarter Length of one quarter of the circumference.
 * @return Full rational wall with the same knot scale as its trim.
 */
Surface Wall(const PlaneForm& frame, double radius, double height, double quarter) {
    const auto rim = Detail::RimCurve(frame, radius, {0., 4.});
    const auto v   = Basis::Create(1, std::array{0., 0., height, height});
    if (!rim || !v) {
        return {};
    }
    const auto          original = rim->Space().Knots();
    std::vector<double> knots(original.begin(), original.end());
    for (auto& t : knots) {
        t *= quarter;
    }
    auto u = Basis::Adopt(2, std::move(knots));
    if (!u) {
        return {};
    }
    Tensor net{
        {std::move(*u), *v},
        {}
    };
    const auto axis = height * glm::cross(frame.du_, frame.dv_);
    const auto row  = rim->Controls();
    net.controls_.reserve(2 * row.size());
    net.controls_.insert(net.controls_.end(), row.begin(), row.end());
    for (const auto& p : row) {
        net.controls_.push_back(p + glm::dvec4(p.w * axis, 0.));
    }
    return Surface::Nurbs(std::move(net));
}

/**
 * @brief Constructs the UV Hermite polygon from one support's position and velocity.
 * @param basis Common sheet basis.
 * @param samples Balanced trace with both seam occurrences.
 * @param jet Maps a sample to a parameter pair and its derivative.
 * @return Polynomial trim in forward edge order.
 */
std::optional<Curve> Trim(const Basis& basis, std::span<const Sample> samples, const auto& jet) {
    std::vector<glm::dvec4> poles;
    poles.reserve(basis.Count());
    auto a = jet(samples.front());
    poles.emplace_back(a.first, 0., 1.);
    for (std::size_t i = 1; i < samples.size(); ++i) {
        const double width = samples[i].t_ - samples[i - 1].t_;
        const auto   b     = jet(samples[i]);
        poles.emplace_back(a.first + (a.second * width) / 3., 0., 1.);
        poles.emplace_back(b.first - (b.second * width) / 3., 0., 1.);
        poles.emplace_back(b.first, 0., 1.);
        a = b;
    }
    return Curve::Adopt(Basis(basis), std::move(poles));
}
}

/**
 * @brief Builds the sheet alone without allocating either support or its trim.
 * @param radius Cylinder radius.
 * @param height Axial length.
 * @param setback Equal setback.
 * @param upper Selects the far cap.
 * @param frame Stock base.
 * @return Complete ruled sheet or an invalid handle.
 */
Surface ChamferRimSurface(
    double           radius,
    double           height,
    double           setback,
    bool             upper,
    const PlaneForm& frame) {
    std::vector<Sample> samples;
    return TraceSheet(radius, height, setback, upper, frame, samples);
}

/**
 * @brief Reuses the corrected stations for both UV curves, including the unwrapped seam.
 * @param radius Cylinder radius.
 * @param height Axial length.
 * @param setback Distance along either support.
 * @param upper Selects the far cap.
 * @param frame Placement of the original cylinder.
 * @return Contact data only when the wall longitude advances throughout every span.
 */
std::optional<RimTrace>
TraceChamferRim(double radius, double height, double setback, bool upper, const PlaneForm& frame) {
    std::vector<Sample> samples;
    auto                sheet = TraceSheet(radius, height, setback, upper, frame, samples);
    if (!sheet) {
        return {};
    }
    const double quarter = .5 * std::numbers::pi * radius;
    auto         wall    = Wall(frame, radius, height, quarter);
    auto         cap     = Detail::RimFace::Cap(radius, height, upper, frame);
    if (!wall || !cap) {
        return {};
    }

    const auto&  basis  = sheet.ControlNet()->basis_[0];
    const double size   = glm::length(std::get<PlaneForm>(*cap.Form()).du_);
    const double path   = radius - setback;
    const double level  = upper ? height - setback : setback;
    auto         wallUV = Trim(basis, samples, [=](const Sample& p) {
        return std::pair{
            Pair{             quarter * p.u_, level},
            Pair{quarter / (path * p.speed_),    0.}
        };
    });
    auto         capUV  = Trim(basis, samples, [=](const Sample& p) {
        const auto axes = [upper](Pair q) { return upper ? Pair{q.y, -q.x} : Pair{-q.x, q.y}; };
        return std::pair{.5 + (path * axes(p.ray_)) / size, axes(p.tangent_) / size};
    });
    if (!wallUV || !capUV) {
        return {};
    }
    const auto poles = wallUV->Controls();
    for (std::size_t i = 1; i < poles.size(); ++i) {
        if (!(poles[i].x > poles[i - 1].x)) {
            return {};
        }
    }
    return RimTrace{
        std::move(sheet),
        std::move(wall),
        std::move(cap),
        std::move(*wallUV),
        std::move(*capUV),
        upper};
}

/**
 * @brief Locates the planar cap and the cylindrical wall without changing the snapshot.
 * @param body Complete cylinder or tube.
 * @param edge Physical rim edge on the exterior wall.
 * @param setback Equal distances along the cap and wall.
 * @return Full chamfer support with its seam aligned to the stock.
 */
Surface ChamferRimSurface(const Body& body, std::size_t edge, double setback) {
    const auto profile = Detail::ReadCompleteRoundProfile(body);
    if (!profile) {
        return {};
    }
    const auto  rim   = Detail::RoundRim(body, edge);
    const auto& outer = *profile->outer_;
    if ((rim != 1 && rim != 2) || outer.radius_ != outer.end_radius_ ||
        (profile->inner_ && !(outer.radius_ - setback > profile->inner_->radius_))) {
        return {};
    }
    const PlaneForm frame{outer.origin_, outer.x_, glm::cross(outer.z_, outer.x_)};
    return ChamferRimSurface(outer.radius_, outer.height_, setback, rim == 2, frame);
}

}
