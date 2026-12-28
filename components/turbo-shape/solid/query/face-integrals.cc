/**
 * @file face-integrals.cc
 * @brief Integrates oriented trim spans and their surface columns in native parameters.
 * @details Adapted from NVIDIA USD BRep SmFace.cpp. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "face-integrals.h"

#include "face-quadrature.h"
#include "solid/curve/curve-values.h"
#include "solid/nurbs/basis-rows.h"
#include "solid/nurbs/homogeneous.h"
#include "solid/surface/tensor-evaluator.h"

#include <algorithm>
#include <cmath>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid {
namespace {

/**
 * @brief Leading area error control followed by area, volume and eight triples.
 */
using Values = std::array<double, 27>;

/**
 * @brief Packs enabled equations after the area component used for step control.
 * @details Zero denotes a missing output. Active slots follow the order of
 * SmPrecisePropertyLayout even when volume is requested without area.
 */
struct PropertyLayout {
    /**
     * @brief Number of active equations including the area control equation.
     */
    std::size_t count_ = 1;

    /**
     * @brief Optional area and signed flux slots.
     */
    std::size_t area_, volume_;

    /**
     * @brief Start of each selected moment triple, in FaceIntegrals order.
     */
    std::array<std::size_t, 8> moments_{};

    /**
     * @brief Assigns consecutive indices once for a complete face.
     * @param properties Validated property selection.
     */
    explicit PropertyLayout(FaceProperty properties) noexcept {
        const auto add = [&](FaceProperty flag, std::size_t size) -> std::size_t {
            if ((static_cast<unsigned>(flag) & static_cast<unsigned>(properties)) == 0) {
                return 0;
            }
            count_ += size;
            return count_ - size;
        };
        area_       = add(FaceProperty::AREA, 1);
        volume_     = add(FaceProperty::VOLUME, 1);
        moments_[0] = add(FaceProperty::AREA_FIRST_MOMENTS, 3);
        for (unsigned i = 1; i < 4; ++i) {
            moments_[i] = add(FaceProperty::AREA_SECOND_MOMENTS, 3);
        }
        moments_[4] = add(FaceProperty::VOLUME_FIRST_MOMENTS, 3);
        for (unsigned i = 5; i < 8; ++i) {
            moments_[i] = add(FaceProperty::VOLUME_SECOND_MOMENTS, 3);
        }
    }
};

/**
 * @brief Caches the U basis for each column and the active rational patch.
 * @details Unweighted splines use the native product of basis derivatives without
 * dividing by a computed partition of unity. Keep the U-major pole reduction.
 */
class FaceColumn {
public:

    /**
     * @brief Classifies a support once per face.
     * @param support Borrowed original surface.
     */
    explicit FaceColumn(const Surface& support) : surface_(support), net_(support.ControlNet()) {
        if (net_ && std::ranges::any_of(net_->controls_, [](const auto& p) { return p.w != 1.; })) {
            rational_.emplace(*net_);
        }
    }

    /**
     * @brief Fixes U for all the evaluations of one inner integration.
     * @param u Native longitude.
     * @return True for a usable column.
     */
    bool Prepare(double u) {
        u_ = u;
        if (!net_) {
            return true;
        }
        const auto& a   = net_->basis_[0];
        u_              = std::clamp(u, a.Range().x, a.Range().y);
        const auto span = a.Span(u_);
        first_          = span - a.Degree();
        return Detail::FillShortRows<false, false>(a, span, u_, rows_);
    }

    /**
     * @brief Evaluates the first partials along a prepared column.
     * @param v Native coordinate.
     * @return Jet on the current support, absent on invalid input.
     */
    std::optional<SurfaceJet> At(double v) {
        if (!net_) {
            return surface_.Jet(u_, v, 1);
        }
        if (rational_) {
            return rational_->Column(first_ + net_->basis_[0].Degree(), rows_, v);
        }
        const auto& [a, b] = net_->basis_;
        v                  = std::clamp(v, b.Range().x, b.Range().y);
        const auto span    = b.Span(v);
        Rows       column;
        if (!Detail::FillShortRows<false, false>(b, span, v, column)) {
            return {};
        }
        SurfaceJet  jet;
        const auto* start = net_->controls_.data() + (span - b.Degree()) * a.Count() + first_;
        for (unsigned i = 0; i <= a.Degree(); ++i) {
            for (unsigned j = 0; j <= b.Degree(); ++j) {
                const auto p = glm::dvec3(start[i + j * a.Count()]);
                jet.point_ += (rows_[0][i] * column[0][j]) * p;
                jet.du_ += (rows_[1][i] * column[0][j]) * p;
                jet.dv_ += (rows_[0][i] * column[1][j]) * p;
            }
        }
        return jet;
    }

private:

    using Rows = std::array<std::array<double, 17>, 3>;
    const Surface&                         surface_;
    const Tensor*                          net_;
    std::optional<Detail::TensorEvaluator> rational_;
    Rows                                   rows_;
    std::size_t                            first_ = 0;
    double                                 u_     = 0.;
};

/**
 * @brief Sets the original per-component minimum scale for both integrations.
 * @param layout Packed equations of this face.
 * @param estimate Estimated area of the face.
 * @param distance Distance of its box from the computation origin.
 * @return Error scale in the same order as the column integrals.
 */
Values Scale(const PropertyLayout& layout, double estimate, double distance) {
    Values scale{};
    scale[0] = estimate / 10.;
    if (layout.area_) {
        scale[layout.area_] = 1.e20;
    }
    const double length = std::max(std::sqrt(estimate), distance / 10.);
    if (layout.volume_) {
        scale[layout.volume_] = scale[0] * length;
    }

    /*
     * The reference release folds the exponent two into one multiplication.
     * A runtime pow call can round differently and change the next adaptive step.
     */
    const double     square = (layout.moments_[1] || layout.moments_[4]) ? length * length : 0.;
    const double     cube   = layout.moments_[5] ? std::pow(length, 3.) : 0.;
    const std::array powers{length, square, square, square, square, cube, cube, cube};
    for (std::size_t i = 0; i < powers.size(); ++i) {
        if (const auto slot = layout.moments_[i]) {
            std::fill_n(scale.begin() + slot, 3, scale[0] * powers[i]);
        }
    }
    return scale;
}

/**
 * @brief Computes the requested area and signed flux densities in the translated frame.
 * @param layout Packed equations of this face.
 * @param jet Position and first partials on the original surface.
 * @param origin Common origin for all faces.
 * @return Step control equation followed by selected densities in native order.
 */
Values Density(const PropertyLayout& layout, const SurfaceJet& jet, const glm::dvec3& origin) {
    const auto   n = glm::cross(jet.du_, jet.dv_);
    const double a = glm::length(n);
    Values       result{};
    result[0] = glm::length(jet.du_) > 0. ? a : 0.;
    if (layout.area_) {
        result[layout.area_] = a;
    }

    const auto   p = jet.point_ - origin;
    const double x = p.x, y = p.y, z = p.z;
    const auto   triple = [&](std::size_t slot, double first, double second, double third) {
        result[slot]     = first;
        result[slot + 1] = second;
        result[slot + 2] = third;
    };
    const auto& m = layout.moments_;
    if (m[0]) {
        triple(m[0], x * a, y * a, z * a);
    }
    if (m[1]) {
        const double xx = x * x, yy = y * y, zz = z * z;
        triple(m[1], xx * a, yy * a, zz * a);
        triple(m[2], y * z * a, z * x * a, x * y * a);
        triple(m[3], (yy + zz) * a, (xx + zz) * a, (xx + yy) * a);
    }
    if (!layout.volume_ && !m[4] && !m[5]) {
        return result;
    }

    const double squared = glm::dot(n, n);
    const double nz      = squared > 1.e-24 && std::abs(squared - 1.) > 1.e-24 ? n.z / a : n.z;
    const double v       = a * z * nz;
    if (layout.volume_) {
        result[layout.volume_] = v;
    }
    if (m[4]) {
        triple(m[4], x * v, y * v, z * v / 2.);
    }
    if (m[5]) {
        const double xx = x * x, yy = y * y, zz = z * z;
        triple(m[5], xx * v, yy * v, (zz / 3.) * v);
        triple(m[6], y * z * v / 2., z * x * v / 2., x * y * v);
        triple(m[7], (yy + zz / 3.) * v, (xx + zz / 3.) * v, (xx + yy) * v);
    }
    return result;
}

/**
 * @brief Verifies finite rational loops without connecting distinct holes.
 * @param boundary Directed UV curves arranged by loop.
 * @return False if a trim leaves a gap, has a pole or uses a nonzero third coordinate.
 */
bool Closed(std::span<const Curve> boundary) {
    const auto same = [](const auto& a, const auto& b) {
        return Detail::SameAbscissa(a.x, b.x) && Detail::SameAbscissa(a.y, b.y);
    };
    glm::dvec3 start{}, previous{};
    bool       open = false;
    for (const auto& curve : boundary) {
        for (const auto& p : curve.Controls()) {
            if (!(p.w > 0.) || p.z != 0.) {
                return false;
            }
        }
        const auto range = curve.Space().Range();
        const auto a = curve.Point(range.x), b = curve.Point(range.y);
        if (!a || !b || (open && !same(*a, previous))) {
            return false;
        }
        if (!open) {
            start = *a;
        }
        previous = *b;
        open     = !same(start, previous);
    }
    return !open && !boundary.empty();
}

/**
 * @brief Integrates a single directed trim, restarting the outer solver at each knot.
 * @param curve Native UV boundary.
 * @param active Number of packed equations.
 * @param scale Common error scale.
 * @param accuracy Reduced relative accuracy.
 * @param column Surface integral for one UV value and U derivative.
 * @return Edge contribution, or no value when all five starting steps fail.
 */
std::optional<Values> EdgeIntegral(
    const Curve&  curve,
    std::size_t   active,
    const Values& scale,
    double        accuracy,
    const auto&   column) {
    const auto& basis = curve.Space();
    const auto  knots = basis.Knots();
    const bool  rational =
        std::ranges::any_of(curve.Controls(), [](const auto& p) { return p.w != 1.; });
    Values     total{};
    const auto sample = [&](double t) -> std::optional<Values> {
        t = std::clamp(t, basis.Range().x, basis.Range().y);
        const auto                            span = basis.Span(t);
        std::array<std::array<double, 17>, 3> rows;
        if (!Detail::FillShortRows<true, false>(basis, span, t, rows)) {
            return {};
        }
        const auto* poles = curve.Controls().data() + span - basis.Degree();
        const auto  jet = Detail::ReduceCurve<1, glm::dvec3>(rows, poles, basis.Degree(), rational);
        if (!jet) {
            return {};
        }
        return column((*jet)[0], (*jet)[1].x);
    };
    for (std::size_t i = basis.Degree(); i < basis.Count(); ++i) {
        if (knots[i] == knots[i + 1]) {
            continue;
        }
        std::optional<Values> part;
        for (const double divisor : {2., 8., 64., 512., 4096.}) {
            part = Detail::IntegrateFaceSpan<27>(
                knots[i], knots[i + 1], divisor, accuracy, scale, sample, active);
            if (part) {
                break;
            }
        }
        if (!part) {
            return {};
        }
        for (std::size_t j = 0; j < active; ++j) {
            total[j] += (*part)[j];
        }
    }
    return total;
}
}

/**
 * @brief Reduces Green's boundary integral to V columns times the negative U velocity.
 * @param support Original surface.
 * @param boundary Directed trim loops in UV.
 * @param minimumV Lower integration level.
 * @param estimatedArea Area scale for error control.
 * @param origin Origin for all moments.
 * @param distance Lower distance from the face box to the origin.
 * @param reversed True for a face directed against the support normal.
 * @param accuracy Requested relative accuracy.
 * @return Signed face contributions or no result on invalid geometry or nonconvergence.
 */
std::optional<FaceIntegrals> FaceIntegrals::Compute(
    const Surface&         support,
    std::span<const Curve> boundary,
    double                 minimumV,
    double                 estimatedArea,
    const glm::dvec3&      origin,
    double                 distance,
    bool                   reversed,
    double                 accuracy) {
    return ComputeSelected(
        FaceProperty::ALL,
        support,
        boundary,
        minimumV,
        estimatedArea,
        origin,
        distance,
        reversed,
        accuracy);
}

/**
 * @brief Integrates the packed property groups using a shared area error estimate.
 * @param properties Selected integral groups.
 * @param support Original surface.
 * @param boundary Directed trim loops in UV.
 * @param minimumV Lower integration level.
 * @param estimatedArea Area scale for error control.
 * @param origin Origin for all moments.
 * @param distance Lower distance from the face box to the origin.
 * @param reversed True for a face directed against the support normal.
 * @param accuracy Requested relative accuracy.
 * @return Selected contributions or no result on invalid geometry or nonconvergence.
 */
std::optional<FaceIntegrals> FaceIntegrals::ComputeSelected(
    FaceProperty           properties,
    const Surface&         support,
    std::span<const Curve> boundary,
    double                 minimumV,
    double                 estimatedArea,
    const glm::dvec3&      origin,
    double                 distance,
    bool                   reversed,
    double                 accuracy) {
    const auto mask = static_cast<unsigned>(properties);
    if (!mask || mask > static_cast<unsigned>(FaceProperty::ALL) || !support ||
        !std::isfinite(minimumV) || !Detail::Finite(origin) ||
        !(std::isfinite(estimatedArea) && estimatedArea > 0. && std::isfinite(distance) &&
          distance >= 0. && std::isfinite(accuracy) && accuracy > 0.) ||
        !Closed(boundary)) {
        return {};
    }
    const PropertyLayout layout(properties);
    const auto           scale = Scale(layout, estimatedArea, distance);
    if (!std::all_of(scale.begin(), scale.begin() + layout.count_, [](double v) {
            return std::isfinite(v);
        })) {
        return {};
    }
    FaceColumn   evaluator(support);
    const double tolerance = (accuracy < 1.e-12 ? 1.e-24 : accuracy) / 10.;
    const auto   column    = [&](const glm::dvec3& uv, double du) -> std::optional<Values> {
        if (std::abs(du) <= 1.e-12 || Detail::SameAbscissa(uv.y, minimumV) ||
            Detail::SameAbscissa((uv.y - minimumV) / 2., 1.e-12)) {
            return Values{};
        }
        if (!evaluator.Prepare(uv.x)) {
            return {};
        }
        const auto strip = [&](double v) -> std::optional<Values> {
            const auto jet = evaluator.At(v);
            if (!jet) {
                return {};
            }
            return Density(layout, *jet, origin);
        };
        auto value = Detail::IntegrateFaceSpan<27>(
            minimumV, uv.y, 2., tolerance, scale, strip, layout.count_);
        if (!value) {
            return {};
        }
        for (std::size_t i = 0; i < layout.count_; ++i) {
            auto& entry = (*value)[i];
            entry       = entry * du * -1.;
        }
        return value;
    };
    FaceIntegrals result;
    const double  sign = reversed ? -1. : 1.;
    for (const auto& curve : boundary) {
        const auto edge = EdgeIntegral(curve, layout.count_, scale, tolerance, column);
        if (!edge) {
            return {};
        }
        // Slot zero carries the area control equation even for volume-only queries.
        result.area_ += (*edge)[layout.area_];
        if (layout.volume_) {
            result.volume_ += (*edge)[layout.volume_] * sign;
        }
        for (std::size_t i = 0; i < result.moments_.size(); ++i) {
            const auto k = layout.moments_[i];
            if (!k) {
                continue;
            }
            result.moments_[i] +=
                glm::dvec3((*edge)[k], (*edge)[k + 1], (*edge)[k + 2]) * (i < 4 ? 1. : sign);
        }
    }
    if (!(std::isfinite(result.area_) && result.area_ > 0. && std::isfinite(result.volume_)) ||
        !std::ranges::all_of(result.moments_, [](const auto& m) { return Detail::Finite(m); })) {
        return {};
    }
    if (!layout.area_) {
        result.area_ = 0.;
    }
    return result;
}

}
