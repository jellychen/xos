/**
 * @file face-surface.cc
 * @brief Classifies stored surfaces and compares their exact parameter data.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "face-surface.h"
#include "solid/affine/orthogonal.h"
#include "solid/datum/cone-axis.h"
#include "solid/nurbs/homogeneous.h"
#include "solid/surface/revolved-patch.h"

#include <algorithm>
#include <cmath>

namespace XOS::TS::Solid {

namespace {
using Kind  = FaceSurfaceKind;
using Point = glm::dvec3;

/**
 * @brief Places a conical support at the apex with direction toward increasing radius.
 * @param form Checked axial label.
 * @return Analytic descriptor or no value on singular input.
 */
std::optional<FaceSurface> Describe(const AxialForm& form) {
    auto z = form.z_;
    if (!Detail::Unitize(z)) {
        return {};
    }
    if (form.kind_ == AxialKind::SPHERE) {
        return FaceSurface{Kind::SPHERE, form.origin_, z, form.radius_};
    }
    if (form.kind_ == AxialKind::TORUS) {
        return FaceSurface{Kind::TORUS, form.origin_, z, form.radius_, form.end_radius_};
    }
    if (form.radius_ == form.end_radius_) {
        return FaceSurface{Kind::CYLINDER, form.origin_, z, form.radius_};
    }
    const auto cone = Detail::ConeAxis(form);
    if (!cone) {
        return {};
    }
    return FaceSurface{
        Kind::CONE, cone->first.origin_, cone->first.direction_, 0., 0., cone->second};
}

/**
 * @brief Extracts the analytic label without converting an attached parameter spline.
 * @param face Exact record.
 * @return Borrowed label or null.
 */
const AxialForm* Label(const FaceExact& face) {
    if (const auto* stored = std::get_if<AxialForm>(&face.surface_)) {
        return stored;
    }
    return std::get_if<AxialForm>(std::get<Surface>(face.surface_).Form());
}

/**
 * @brief Compares corresponding polynomial or rational controls without squaring a large distance.
 * @param a First net.
 * @param b Second net.
 * @param tol Euclidean tolerance.
 * @return True when knots, dimensions, weights and points match.
 */
bool NetsAgree(const Tensor& a, const Tensor& b, double tol) {
    if (a.controls_.size() != b.controls_.size()) {
        return false;
    }
    for (unsigned d = 0; d < 2; ++d) {
        const auto& x = a.basis_[d];
        const auto& y = b.basis_[d];
        if (x.Degree() != y.Degree() ||
            !std::ranges::equal(x.Knots(), y.Knots(), [](double s, double t) {
                return std::abs(s - t) <= 1.e-12 * (1. + std::max(std::abs(s), std::abs(t)));
            })) {
            return false;
        }
    }
    bool weightedA = false, weightedB = false;
    for (std::size_t i = 0; i < a.controls_.size(); ++i) {
        const auto& p = a.controls_[i];
        const auto& q = b.controls_[i];
        weightedA |= p.w != 1.;
        weightedB |= q.w != 1.;
        if (!(p.w > 0. && q.w > 0.) || std::abs(p.w - q.w) > 1.e-12 * std::max(p.w, q.w)) {
            return false;
        }
        const auto delta = glm::abs(Point(p) / p.w - Point(q) / q.w);
        if (!(delta.x <= tol && delta.y <= tol && delta.z <= tol)) {
            return false;
        }
        if (tol > 0.) {
            const auto scaled = delta / tol;
            if (glm::dot(scaled, scaled) > 1.) {
                return false;
            }
        }
    }
    return weightedA == weightedB;
}
}

/**
 * @brief Reads a plane or a certified analytic surface of revolution.
 * @param body Immutable snapshot.
 * @param face Zero-based face index.
 * @return Recognized support or no value.
 */
std::optional<FaceSurface> AnalyticFace(const Body& body, std::size_t face) {
    const auto record = body.ExactFace(face);
    if (!record) {
        return {};
    }
    if (const auto* label = Label(*record)) {
        return Describe(*label);
    }
    const auto& surface = std::get<Surface>(record->surface_);
    if (const auto* plane = std::get_if<PlaneForm>(surface.Form())) {
        auto normal = glm::cross(plane->du_, plane->dv_);
        if (!Detail::Unitize(normal)) {
            return {};
        }
        return FaceSurface{Kind::PLANE, plane->origin_, normal};
    }
    const auto patch = RecognizeRevolution(surface);
    if (patch && patch->analytic_) {
        return Describe(*patch->analytic_);
    }
    if (const auto cylinder = Detail::SplineCylinder(surface)) {
        return Describe(*cylinder);
    }
    return {};
}

/**
 * @brief Tests the recorded rotation line of an analytic or placed revolved face.
 * @param face Exact face with original analytic label when available.
 * @param axis Proposed rotation line.
 * @param tolerance Spatial tolerance.
 * @param reach Distance used to test angular divergence.
 * @return True if the two lines are coaxial.
 */
bool TurnsAbout(
    const FaceExact&    face,
    const RotationAxis& axis,
    double              tolerance,
    double              reach) noexcept {
    RotationAxis actual;
    if (const auto* label = Label(face)) {
        actual = {label->origin_, label->z_};
    } else {
        const auto* rotation = std::get_if<Revolution>(std::get<Surface>(face.surface_).Form());
        if (!rotation) {
            return false;
        }
        actual = {
            Point(rotation->transform_ * glm::dvec4(rotation->origin_, 1.)),
            Point(rotation->transform_ * glm::dvec4(rotation->axis_, 0.))};
    }
    return AreCoaxial(actual, axis, tolerance, reach);
}

/**
 * @brief Compares exact labels or corresponding spline knots and poles without resampling.
 * @param a First face record.
 * @param b Second face record.
 * @param tolerance Maximum Euclidean control-point displacement.
 * @return True for matching records.
 */
bool SameExactSurface(const FaceExact& a, const FaceExact& b, double tolerance) noexcept {
    if (!(tolerance >= 0. && std::isfinite(tolerance))) {
        return false;
    }
    const auto* x = Label(a);
    const auto* y = Label(b);
    if (x || y) {
        return x && y && x->kind_ == y->kind_ && x->origin_ == y->origin_ && x->x_ == y->x_ &&
               x->z_ == y->z_ && x->radius_ == y->radius_ && x->height_ == y->height_ &&
               x->end_radius_ == y->end_radius_;
    }
    const auto* p = std::get<Surface>(a.surface_).Form();
    const auto* q = std::get<Surface>(b.surface_).Form();
    if (!p || !q || p->index() != q->index()) {
        return false;
    }
    if (p == q) {
        return true;
    }
    if (const auto* first = std::get_if<PlaneForm>(p)) {
        const auto& other = std::get<PlaneForm>(*q);
        return first->origin_ == other.origin_ && first->du_ == other.du_ &&
               first->dv_ == other.dv_;
    }
    if (const auto* net = std::get_if<Tensor>(p)) {
        return NetsAgree(*net, std::get<Tensor>(*q), tolerance);
    }
    const auto& m = std::get<Revolution>(*p);
    const auto& n = std::get<Revolution>(*q);
    return m.origin_ == n.origin_ && m.axis_ == n.axis_ && m.transform_ == n.transform_ &&
           m.swap_ == n.swap_ && m.profile_.Space().Degree() == n.profile_.Space().Degree() &&
           std::ranges::equal(m.profile_.Space().Knots(), n.profile_.Space().Knots()) &&
           std::ranges::equal(m.profile_.Controls(), n.profile_.Controls());
}

}
