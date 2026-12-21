/**
 * @file inertia.cc
 * @brief Measures individual trimmed faces and the inertia tensor of a closed solid.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "body.h"
#include "body-data.h"
#include "moments.h"

#include <cmath>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid {

namespace {
using Point = glm::dvec3;

/**
 * @brief Forms the three mixed products in SolidCore's yz, zx, xy order.
 * @param p Point in a centroid frame parallel to the world axes.
 * @return Products without the negative sign of the inertia tensor.
 */
Point Products(const Point& p) noexcept {
    return {p.y * p.z, p.z * p.x, p.x * p.y};
}

/**
 * @brief Accumulates the unit-density second moments of a planar boundary.
 * @details For each oriented triangle, integrate the tetrahedron from the centroid
 * to its three double-precision vertices. Barycentric squares integrate to V/10
 * and distinct pairs to V/20. Signed volumes account for concavities and holes.
 * @param data Verified planar snapshot, with its exact indexed triangle partition.
 * @param squares Receives the integrals of squared coordinates.
 * @param products Receives the integrals of mixed coordinates.
 */
void PlanarMoments(const Detail::BodyData& data, Point& squares, Point& products) noexcept {
    const auto& p = data.shell_.vertices_;
    for (const auto t : data.triangles_) {
        const auto a = p[t.x] - data.centroid_, b = p[t.y] - data.centroid_,
                   c       = p[t.z] - data.centroid_;
        const auto   sum   = a + b + c;
        const double scale = glm::dot(a, glm::cross(b - a, c - a)) / 120.;
        squares += scale * (a * a + b * b + c * c + sum * sum);
        products += scale * (Products(a) + Products(b) + Products(c) + Products(sum));
    }
}
}

/**
 * @brief Measures one face without materializing a display mesh.
 * @param face Dense index within the current snapshot.
 * @return Trimmed surface area, or no result for an invalid or unresolved face.
 */
std::optional<double> Body::FaceArea(std::size_t face) const noexcept {
    if (!data_ || face >= data_->shell_.faces_.size()) {
        return {};
    }
    if (const auto& mass = data_->patch_mass_) {
        return mass->areas_[face];
    }
    const auto& shell = data_->shell_;
    const auto& f     = shell.faces_[face];
    Point       twice{};
    for (unsigned i = 0; i < f.size_; ++i) {
        const auto loop   = shell.loops_[f.first_ + i];
        const auto center = shell.vertices_[shell.uses_[loop.first_].vertex_];
        for (unsigned j = 1; j + 1 < loop.size_; ++j) {
            const auto& use = shell.uses_[loop.first_ + j];
            const auto  a   = shell.vertices_[use.vertex_] - center;
            const auto  b   = shell.vertices_[shell.uses_[use.next_].vertex_] - center;
            twice += glm::cross(a, b);
        }
    }
    const auto area = .5 * glm::length(twice);
    return area > 0. && std::isfinite(area) ? std::optional(area) : std::nullopt;
}

/**
 * @brief Exposes the six central moments before conversion to rotational inertia.
 * @return Unit-density volume moments or no result for an invalid solid or integral.
 */
std::optional<glm::dmat3> Body::CentralMoments() const noexcept {
    if (!data_) {
        return {};
    }
    Point squares{}, products{};
    if (const auto& mass = data_->patch_mass_) {
        squares  = mass->squares_;
        products = mass->products_;
    } else {
        PlanarMoments(*data_, squares, products);
    }

    for (int i = 0; i < 3; ++i) {
        if (!std::isfinite(squares[i]) || !std::isfinite(products[i])) {
            return {};
        }
    }
    return glm::dmat3{
        Point{ squares.x, products.z, products.y},
        Point{products.z,  squares.y, products.x},
        Point{products.y, products.x,  squares.z}
    };
}

/**
 * @brief Assembles the physical inertia tensor from the six independent central moments.
 * @return Symmetric world-axis tensor at unit density, empty on measurement failure.
 */
std::optional<glm::dmat3> Body::Inertia() const noexcept {
    const auto moments = CentralMoments();
    return moments ? Detail::InertiaTensor(*moments) : std::nullopt;
}

}
