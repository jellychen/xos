/**
 * @file record-surface.cc
 * @brief Evaluates unbounded analytic records and native surface forms.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "record-surface.h"

#include "solid/nurbs/homogeneous.h"

#include <cmath>
#include <limits>
#include <mutex>
#include <numbers>

namespace XOS::TS::Solid {

/**
 * @brief Shares immutable projection starts across copies after the first projection.
 */
struct RecordSurface::Starts {
    /**
     * @brief Publishes the prepared projector safely to concurrent readers.
     */
    std::once_flag once_;
    /**
     * @brief Disengaged until a point requires a search.
     */
    std::optional<SurfaceProjector> projector_;
};

namespace {

using XYZ = glm::dvec3;
using UV  = glm::dvec2;

constexpr double kTurn = 2. * std::numbers::pi;

/**
 * @brief Returns successive cosine and sine derivatives through one period.
 * @param t Angle in radians.
 * @return Cosine and sine pairs for derivative orders zero through three.
 */
std::array<UV, 4> Harmonics(double t) noexcept {
    const double c = std::cos(t), s = std::sin(t);
    return {UV(c, s), UV(-s, c), UV(-c, -s), UV(s, -c)};
}

/**
 * @brief Checks both parameters without restricting the natural domain.
 * @param uv Native parameter pair.
 * @return True when both coordinates are finite.
 */
bool FiniteUV(UV uv) noexcept {
    return std::isfinite(uv.x) && std::isfinite(uv.y);
}

}

/**
 * @brief Adopts a validated native plane, tensor or placed revolution.
 * @param surface Immutable parametric surface.
 * @return Evaluator retaining the native parameterization or no value.
 */
std::optional<RecordSurface> RecordSurface::Read(Surface surface) {
    if (!surface) {
        return {};
    }
    RecordSurface result;
    result.domain_ = surface.Domain();
    if (!std::holds_alternative<PlaneForm>(*surface.Form())) {
        result.starts_ = std::make_shared<Starts>();
    }
    result.form_ = std::move(surface);
    return result;
}

/**
 * @brief Reads a plane defined by its origin and two points at unit parameters.
 * @param origin Reference position.
 * @param uPoint Position at unit U and zero V.
 * @param vPoint Position at zero U and unit V.
 * @return Plane or no value for singular axes.
 */
std::optional<RecordSurface>
RecordSurface::PlaneThrough(glm::dvec3 origin, glm::dvec3 uPoint, glm::dvec3 vPoint) {
    return Read(Surface::Plane({origin, uPoint - origin, vPoint - origin}));
}

/**
 * @brief Reads an analytic surface without introducing a finite height or changing its axes.
 * @param axis Analytic record with a slope for cones and tube origin for tori.
 * @return Evaluator or no value for invalid geometry.
 */
std::optional<RecordSurface> RecordSurface::Read(const RecordAxis& axis) {
    const auto& f      = axis.frame_;
    const auto  normal = glm::cross(f.du_, f.dv_);
    if (!Detail::Finite(f.origin_) || !Detail::Finite(normal) || !(glm::length(normal) > 0.) ||
        !std::isfinite(axis.radius_) || !std::isfinite(axis.slope_) ||
        !std::isfinite(axis.minor_) || !std::isfinite(axis.tube_)) {
        return {};
    }
    RecordSurface result;
    result.form_     = axis;
    auto& domain     = result.domain_;
    domain.range_[0] = UV(0., kTurn);
    domain.period_.x = kTurn;
    switch (axis.kind_) {
    case RecordKind::CYLINDER:
    case RecordKind::CONE:     break;
    case RecordKind::SPHERE:   domain.range_[1] = UV(-.25 * kTurn, .25 * kTurn); break;
    case RecordKind::TORUS:
        domain.range_[1] = UV(0., kTurn);
        domain.period_.y = kTurn;
        break;
    default: return {};
    }
    return result;
}

/**
 * @brief Infers both degrees and transposes the record into contiguous U rows.
 * @param knots Full U and V knot sequences.
 * @param rows Homogeneous control rows indexed by U then V.
 * @return Owning evaluator or no value for invalid or ragged data.
 */
std::optional<RecordSurface> RecordSurface::ReadSpline(
    std::array<std::vector<double>, 2>       knots,
    std::span<const std::vector<glm::dvec4>> rows) {
    if (rows.empty() || rows.front().empty()) {
        return {};
    }
    const auto            width = rows.size(), height = rows.front().size();
    constexpr std::size_t kMaxKnots = 1U << 18;
    const auto            basis     = [](std::vector<double>& sequence,
                          std::size_t          count) -> std::optional<Basis> {
        if (sequence.size() > kMaxKnots || sequence.size() <= count + 1) {
            return {};
        }
        return Basis::Adopt(
            static_cast<unsigned>(sequence.size() - count - 1), std::move(sequence));
    };
    auto u = basis(knots[0], width), v = basis(knots[1], height);
    if (!u || !v || width > std::vector<glm::dvec4>().max_size() / height) {
        return {};
    }
    for (const auto& row : rows) {
        if (row.size() != height) {
            return {};
        }
    }
    std::vector<glm::dvec4> controls;
    controls.reserve(width * height);
    for (std::size_t j = 0; j < height; ++j) {
        for (const auto& row : rows) {
            controls.push_back(row[j]);
        }
    }
    return Read(Surface::Nurbs(Tensor{
        {std::move(*u), std::move(*v)},
        std::move(controls)
    }));
}

/**
 * @brief Evaluates a point at the original parameters.
 * @param uv Native parameter pair.
 * @return Position or no value when unresolved.
 */
std::optional<glm::dvec3> RecordSurface::Point(glm::dvec2 uv) const noexcept {
    const auto jet = Derivs(uv);
    return jet ? std::optional(jet->point_) : std::nullopt;
}

/**
 * @brief Evaluates the point and both first partial derivatives.
 * @param uv Native parameter pair.
 * @return Point and first derivatives with higher entries zero, or no value.
 */
std::optional<SurfaceJet> RecordSurface::Derivs(glm::dvec2 uv) const noexcept {
    if (!FiniteUV(uv)) {
        return {};
    }
    if (const auto* surface = std::get_if<Surface>(&form_)) {
        return surface->Jet(uv.x, uv.y, 1);
    }
    const auto&  axis = std::get<RecordAxis>(form_);
    const auto&  f    = axis.frame_;
    const auto   z    = glm::cross(f.du_, f.dv_);
    const double c = std::cos(uv.x), s = std::sin(uv.x);
    const auto   r = f.du_ * c + f.dv_ * s, t = f.dv_ * c - f.du_ * s;
    const double radius = axis.radius_;
    SurfaceJet   jet;
    if (axis.kind_ == RecordKind::CYLINDER || axis.kind_ == RecordKind::CONE) {
        const bool   cone = axis.kind_ == RecordKind::CONE;
        const double ring = cone ? radius + uv.y * axis.slope_ : radius;
        jet = {f.origin_ + z * uv.y + r * ring, t * ring, cone ? z + r * axis.slope_ : z};
    } else {
        const bool   sphere = axis.kind_ == RecordKind::SPHERE;
        const double angle  = sphere ? uv.y : uv.y + axis.tube_;
        const double a = std::cos(angle), b = std::sin(angle);
        if (sphere) {
            jet = {
                f.origin_ + (r * a + z * b) * radius, t * (a * radius), (z * a - r * b) * radius};
        } else {
            const double ring = radius + axis.minor_ * a;
            jet               = {
                f.origin_ + r * ring + z * (axis.minor_ * b),
                t * ring,
                (z * a - r * b) * axis.minor_};
        }
    }
    if (!Detail::Finite(jet.point_) || !Detail::Finite(jet.du_) || !Detail::Finite(jet.dv_)) {
        return {};
    }
    return jet;
}

/**
 * @brief Evaluates the triangular derivative table up to total order four.
 * @param uv Native parameter pair.
 * @return Derivatives indexed by U then V or no value when unresolved.
 */
std::optional<SurfacePartials> RecordSurface::Partials(glm::dvec2 uv) const noexcept {
    if (!FiniteUV(uv)) {
        return {};
    }
    if (const auto* surface = std::get_if<Surface>(&form_)) {
        return surface->Partials(uv.x, uv.y);
    }
    const auto& axis   = std::get<RecordAxis>(form_);
    const auto& f      = axis.frame_;
    const auto  z      = glm::cross(f.du_, f.dv_);
    const auto  u      = Harmonics(uv.x);
    const bool  sphere = axis.kind_ == RecordKind::SPHERE, torus = axis.kind_ == RecordKind::TORUS;
    const auto  v = Harmonics(torus ? uv.y + axis.tube_ : uv.y);
    SurfacePartials table{};
    for (unsigned i = 0; i <= 4; ++i) {
        const auto r = f.du_ * u[i % 4].x + f.dv_ * u[i % 4].y;
        for (unsigned j = 0; j <= 4 - i; ++j) {
            const auto cs    = v[j % 4];
            auto&      value = table[i][j];
            if (sphere) {
                value = (r * cs.x + (i ? XYZ(0.) : z * cs.y)) * axis.radius_;
            } else if (torus) {
                const double ring = j ? axis.minor_ * cs.x : axis.radius_ + axis.minor_ * cs.x;
                value             = r * ring + (i ? XYZ(0.) : z * (axis.minor_ * cs.y));
            } else {
                const bool   cone   = axis.kind_ == RecordKind::CONE;
                const double slope  = cone ? axis.slope_ : 0.;
                const double radius = cone ? axis.radius_ + uv.y * slope : axis.radius_;
                const auto   height = i || j > 1 ? XYZ(0.) : (j ? z : z * uv.y);
                value = (j == 0 ? r * radius : (j == 1 && cone ? r * slope : XYZ(0.))) + height;
            }
            if (!i && !j) {
                value = f.origin_ + value;
            }
            if (!Detail::Finite(value)) {
                return {};
            }
        }
    }
    return table;
}

/**
 * @brief Finds native parameters and verifies the spatial residual.
 * @param point World position.
 * @param accept Nonnegative maximum distance, infinity for an unrestricted projection.
 * @param near Optional hint, also used on the axis of a round surface.
 * @return Parameters or no value if the distance check or iteration failed.
 */
std::optional<glm::dvec2>
RecordSurface::Project(glm::dvec3 point, double accept, std::optional<glm::dvec2> near) const {
    if (!Detail::Finite(point) || !(accept >= 0.) || (near && !FiniteUV(*near))) {
        return {};
    }
    if (const auto* surface = std::get_if<Surface>(&form_)) {
        const auto tolerance = std::min(accept, std::numeric_limits<double>::max());
        if (!starts_) {
            return SurfaceProjector(*surface).Project(point, tolerance, near);
        }
        std::call_once(starts_->once_, [&] { starts_->projector_.emplace(*surface); });
        return starts_->projector_->Project(point, tolerance, near);
    }

    const auto&  axis  = std::get<RecordAxis>(form_);
    const auto&  f     = axis.frame_;
    const auto   delta = point - f.origin_;
    const double x = glm::dot(delta, f.du_), y = glm::dot(delta, f.dv_);
    const double h    = glm::dot(delta, glm::cross(f.du_, f.dv_));
    const bool   pole = x == 0. && y == 0.;
    double       u    = pole ? (near ? near->x : 0.) : std::atan2(y, x);
    if (!pole && u < 0.) {
        u += kTurn;
    }
    double v = h;
    if (axis.kind_ == RecordKind::CONE) {
        v = ((std::hypot(x, y) - axis.radius_) * axis.slope_ + h) /
            (1. + axis.slope_ * axis.slope_);
    } else if (axis.kind_ == RecordKind::SPHERE) {
        v = std::atan2(h, std::hypot(x, y));
    } else if (axis.kind_ == RecordKind::TORUS) {
        v = std::fmod(std::atan2(h, std::hypot(x, y) - axis.radius_) - axis.tube_, kTurn);
        if (v < 0.) {
            v += kTurn;
        }
    }
    const UV   uv(u, v);
    const auto foot = Point(uv);
    return foot && glm::distance(*foot, point) <= accept ? std::optional(uv) : std::nullopt;
}

}
