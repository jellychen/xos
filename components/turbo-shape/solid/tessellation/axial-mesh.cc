/**
 * @file axial-mesh.cc
 * @brief Samples analytic surfaces using a separable circular chord bound and shared trigonometry.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "grid.h"

#include "chord.h"

#include "solid/execution.h"
#include "solid/nurbs/homogeneous.h"

#include <limits>
#include <numbers>

namespace XOS::TS::Solid {

namespace Detail {
/**
 * @brief Accumulates angular and meridian error budgets plus float packing error.
 * @param form Exact surface in an orthonormal local frame.
 * @param grid Parameter window and minimum counts.
 * @param options Accuracy and vertex origin.
 * @param mesh Candidate display buffers.
 * @return Failure if the requested detail is beyond the budget or position precision.
 */
MeshStatus SampleAxial(
    const AxialForm&           form,
    Grid&                      grid,
    const TessellationOptions& options,
    RenderMesh&                mesh) {
    const auto [u, v]   = grid.bounds_;
    const auto   origin = form.origin_ - options.origin_;
    const bool   linear = form.kind_ == AxialKind::LINEAR, sphere = form.kind_ == AxialKind::SPHERE;
    const double outer   = sphere   ? form.radius_
                           : linear ? std::max(form.radius_, form.end_radius_)
                                    : form.radius_ + form.end_radius_;
    const double minor   = sphere ? form.radius_ : form.end_radius_;
    const double extent  = glm::length(origin) + outer + (linear ? form.height_ : 0.);
    const double packing = std::numeric_limits<float>::epsilon() * extent;
    const double budget  = options.tolerance_ - packing;
    if (!(budget > 0.) || extent > std::numeric_limits<float>::max()) {
        return MeshStatus::PRECISION;
    }

    /*
     * Orthogonal projection to a meridian first loses at most the outer
     * circular sag. Interpolation on that meridian costs the second sag.
     */
    const double error = linear ? budget : .5 * budget;
    auto&        nx    = grid.steps_[0];
    auto&        ny    = grid.steps_[1];
    nx                 = std::max(nx, Intervals(outer, u.y - u.x, error));
    if (!linear) {
        ny = std::max(ny, Intervals(minor, v.y - v.x, error));
    }
    grid.poles_[2] = sphere && v.x == -std::numbers::pi / 2.;
    grid.poles_[3] = (sphere && v.y == std::numbers::pi / 2.) ||
                     (linear && form.end_radius_ == 0. && v.y == form.height_);
    if (!grid.Fits(options)) {
        return MeshStatus::BUDGET;
    }
    grid.Allocate(mesh, options);
    mesh.deviation_ =
        packing + Sag(outer, (u.y - u.x) / nx) + (linear ? 0. : Sag(minor, (v.y - v.x) / ny));

    const auto              y     = glm::cross(form.z_, form.x_);
    const double            slope = linear ? (form.end_radius_ - form.radius_) / form.height_ : 0.;
    const double            inverse = 1. / std::hypot(1., slope);
    std::vector<glm::dvec3> radial(nx + 1);
    for (std::size_t i = 0; i <= nx; ++i) {
        const double angle = std::lerp(u.x, u.y, double(i) / nx);
        radial[i]          = std::cos(angle) * form.x_ + std::sin(angle) * y;
    }
    if (grid.closed_[0]) {
        radial[nx] = radial[0];
    }
    ForRows(
        ny + 1,
        std::max<std::size_t>(1, 8192 / (nx + 1)),
        [&](std::size_t first, std::size_t last) {
            for (std::size_t j = first; j < last; ++j) {
                const double t =
                    grid.closed_[1] && j == ny ? v.x : std::lerp(v.x, v.y, double(j) / ny);
                const bool   pole   = (j == 0 && grid.poles_[2]) || (j == ny && grid.poles_[3]);
                const double a      = linear ? inverse : std::cos(t),
                             b      = linear ? -slope * inverse : std::sin(t);
                const double radius = pole     ? 0.
                                      : linear ? form.radius_ + slope * t
                                               : (sphere ? 0. : form.radius_) + minor * a;
                const auto   center = origin + form.z_ * (linear ? t : minor * b);
                for (std::size_t i = 0; i <= nx; ++i) {
                    const auto id       = j * (nx + 1) + i;
                    mesh.positions_[id] = glm::vec3(center + radius * radial[i]);
                    mesh.normals_[id]   = glm::vec3(a * radial[i] + b * form.z_);
                    mesh.uvs_[id]       = {float(i) / float(nx), float(j) / float(ny)};
                }
            }
        });
    return MeshStatus::SUCCESS;
}
}

}
