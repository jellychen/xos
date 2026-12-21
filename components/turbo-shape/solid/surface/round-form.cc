/**
 * @file round-form.cc
 * @brief Converts analytic and placed rotations to exact rational tensor surfaces.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "surface.h"
#include "cylinder.h"

#include <array>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid {
namespace {
using Point = glm::dvec3;

/**
 * @brief Builds the profile on the zero meridian with the appropriate quarter grid.
 * @param form Orthonormal axial support.
 * @return Linear, semicircular or full circular profile.
 */
std::optional<Curve> Meridian(const AxialForm& form) {
    const auto& o = form.origin_;
    const auto& x = form.x_;
    const auto& z = form.z_;
    if (form.kind_ == AxialKind::LINEAR) {
        const auto       space = Basis::Create(1, std::array{0., 0., form.height_, form.height_});
        const std::array row{
            glm::dvec4(o + form.radius_ * x, 1.),
            glm::dvec4(o + form.height_ * z + form.end_radius_ * x, 1.)};
        return space ? Curve::Create(*space, row) : std::nullopt;
    }
    if (form.kind_ == AxialKind::TORUS) {
        return Detail::RimCurve({o + form.radius_ * x, x, z}, form.end_radius_, {0., 4.});
    }
    const auto half  = Detail::RimCurve({o, -z, x}, form.radius_, {0., 2.});
    const auto space = Basis::Create(2, std::array{-1., -1., -1., 0., 0., 1., 1., 1.});
    return half && space ? Curve::Create(*space, half->Controls()) : std::nullopt;
}

/**
 * @brief Rotates homogeneous profile poles before applying the affine placement.
 * @param profile Original rational meridian.
 * @param origin Point on the revolution axis.
 * @param axis Unit rotation axis.
 * @param place Affine placement applied after rotation.
 * @param angularU Whether the sweep is the first parameter.
 * @return Four exact quarter turns with identical first and last controls.
 */
Surface Sweep(
    const Curve&      profile,
    const Point&      origin,
    const Point&      axis,
    const glm::dmat4& place,
    bool              angularU) {
    const auto circle = Detail::RimCurve({}, 1., {0., 4.});
    if (!circle) {
        return {};
    }
    Tensor net{
        {circle->Space(), profile.Space()},
        {}
    };
    if (!angularU) {
        std::swap(net.basis_[0], net.basis_[1]);
    }
    const auto n = profile.Controls().size();
    const auto m = circle->Controls().size();
    net.controls_.resize(n * m);
    for (std::size_t j = 0; j < n; ++j) {
        const auto p = profile.Controls()[j];
        const auto d = Point(p) - p.w * origin;
        const auto r = d - glm::dot(d, axis) * axis;
        const auto s = glm::cross(axis, r);
        for (std::size_t i = 0; i < m; ++i) {
            const auto q      = circle->Controls()[i];
            const auto turned = q.w * p + glm::dvec4((q.x - q.w) * r + q.y * s, 0.);
            net.controls_[angularU ? j * m + i : i * n + j] = place * turned;
        }
    }
    return Surface::Nurbs(std::move(net));
}
}

/**
 * @brief Expands a complete turn into a clamped tensor on the rational quarter grid.
 * @return Exact bounded chart or an empty handle for planes and invalid surfaces.
 */
Surface Surface::ToNurbs() const {
    if (std::get_if<Tensor>(Form())) {
        return *this;
    }
    if (const auto* turn = std::get_if<Revolution>(Form())) {
        return Sweep(turn->profile_, turn->origin_, turn->axis_, turn->transform_, turn->swap_);
    }
    const auto* form = std::get_if<AxialForm>(Form());
    if (!form) {
        return {};
    }
    const auto profile = Meridian(*form);
    if (!profile) {
        return {};
    }
    auto result = Sweep(*profile, form->origin_, form->z_, glm::dmat4(1.), true);
    if (result && form->kind_ == AxialKind::LINEAR) {
        result.linear_ = std::make_shared<const AxialForm>(*form);
    }
    return result;
}

}
