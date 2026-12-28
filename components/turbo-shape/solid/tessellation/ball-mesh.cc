/**
 * @file ball-mesh.cc
 * @brief Samples the complete two-pole chart with shared seam positions and native UVs.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "chord.h"
#include "grid.h"
#include "solid/execution.h"
#include "solid/topo/ball-form.h"

#include <limits>
#include <numbers>
#include <glm/geometric.hpp>
#include <glm/matrix.hpp>

namespace XOS::TS::Solid {
namespace Detail {
namespace {

/**
 * @brief Maps uniform quarter-turn angles to the rational quadratic knot intervals.
 * @param fraction Angle as a fraction of the entire sweep.
 * @param arcs Number of quarter arcs.
 * @return Unit spline coordinate, retaining the upper seam endpoint.
 */
float Parameter(double fraction, unsigned arcs) noexcept {
    const double angle = fraction * arcs;
    const double first = std::floor(angle);
    const double part  = angle - first;
    const double a     = std::sin(part * (std::numbers::pi / 4.));
    const double b     = std::sin((1. - part) * (std::numbers::pi / 4.));
    return float((first + a / (a + b)) / arcs);
}
}

/**
 * @brief Samples a full placed sphere while sharing both singular ends after welding.
 * @param tolerance Positive total error budget.
 * @param origin Render origin in world coordinates.
 * @return Outward mesh with native parameters or a diagnostic and empty buffers.
 */
RenderMesh BallForm::Mesh(double tolerance, const glm::dvec3& origin) const {
    /*
     * The largest scale bounds sag in either parameter. Reserve room for
     * rounding before selecting the two angular step counts.
     */
    using Point = glm::dvec3;
    const Point x(place_[0]), y(place_[1]), z(place_[2]);
    const Point center = center_.x * x + center_.y * y + center_.z * z + Point(place_[3]) - origin;
    /*
     * The maximum absolute row sum of the Gram matrix bounds the squared
     * stretch even when the three placed radius vectors are oblique.
     */
    const glm::dmat3 linear(place_);
    const auto       gram    = glm::transpose(linear) * linear;
    const auto       sum     = glm::abs(gram[0]) + glm::abs(gram[1]) + glm::abs(gram[2]);
    const double     r       = radius_ * std::sqrt(std::max({sum.x, sum.y, sum.z}));
    const double     extent  = glm::length(center) + r;
    const double     packing = std::numeric_limits<float>::epsilon() * extent;
    const double     error   = .5 * (tolerance - packing);
    RenderMesh       mesh;
    if (!(error > 0.) || extent > std::numeric_limits<float>::max()) {
        mesh.status_ = MeshStatus::PRECISION;
        return mesh;
    }
    constexpr double kPi = std::numbers::pi;
    const auto       nx = Intervals(r, 2. * kPi, error), ny = Intervals(r, kPi, error);
    Grid             grid;
    grid.steps_  = {nx, ny};
    grid.poles_  = {false, false, true, true};
    grid.closed_ = {true, false};
    TessellationOptions options;
    options.origin_    = origin;
    options.tolerance_ = tolerance;
    if (!grid.Fits(options)) {
        mesh.status_ = MeshStatus::BUDGET;
        return mesh;
    }
    grid.Allocate(mesh, options);
    mesh.deviation_ = packing + Sag(r, 2. * kPi / nx) + Sag(r, kPi / ny);
    /*
     * Normals use the inverse transpose. Compute each longitude once, leaving
     * contiguous rows for independent workers and the common weld pass.
     */
    const auto         directions = glm::transpose(glm::inverse(linear));
    const Point        a = directions[0], b = directions[1], c = directions[2];
    std::vector<Point> radial(nx + 1), normal(nx + 1);
    std::vector<float> u(nx + 1);
    const bool         reflected = glm::determinant(linear) < 0.;
    for (std::size_t i = 0; i <= nx; ++i) {
        const double f  = double(reflected ? nx - i : i) / nx;
        const double t  = (i == 0 || i == nx) ? 0. : 2. * kPi * f;
        const double cs = std::cos(t), sn = std::sin(t);
        radial[i] = cs * x + sn * y;
        normal[i] = cs * a + sn * b;
        u[i]      = Parameter(f, 4);
    }
    ForRows(
        ny + 1,
        std::max<std::size_t>(1, 8192 / (nx + 1)),
        [&](std::size_t first, std::size_t last) {
            for (std::size_t j = first; j < last; ++j) {
                const double f  = double(j) / ny;
                const double t  = kPi * (f - .5);
                const double cs = j == 0 || j == ny ? 0. : std::cos(t), sn = std::sin(t);
                const auto   base = center + (radius_ * sn) * z;
                const auto   v    = Parameter(f, 2);
                for (std::size_t i = 0; i <= nx; ++i) {
                    const auto index       = j * (nx + 1) + i;
                    mesh.positions_[index] = base + (radius_ * cs) * radial[i];
                    mesh.normals_[index]   = glm::normalize(cs * normal[i] + sn * c);
                    mesh.uvs_[index]       = {u[i], v};
                }
            }
        });
    const auto status = grid.Connect(mesh);
    if (status != MeshStatus::SUCCESS) {
        RenderMesh failure;
        failure.status_ = status;
        return failure;
    }
    mesh.triangle_faces_.resize(mesh.triangles_.size(), 0);
    mesh.status_ = MeshStatus::SUCCESS;
    return mesh;
}
}

}
