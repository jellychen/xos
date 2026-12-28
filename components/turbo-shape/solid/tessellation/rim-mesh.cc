/**
 * @file rim-mesh.cc
 * @brief Samples traced chamfers without splitting a shared spatial rail.
 * @details Uses the periodic parameter seams of NVIDIA USD BRep. See solid/NOTICE.
 */

#include "chord.h"
#include "options.h"
#include "solid/blend/rail-zone.h"
#include "solid/topo/periodic-turn.h"
#include "solid/topo/shell-audit.h"
#include "solid/topo/trim-geometry.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <numbers>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid::Detail {
namespace {

using Index            = std::uint32_t;
using Point            = glm::dvec3;
constexpr double kTurn = 2. * std::numbers::pi;

/**
 * @brief Maps polar angle to the rational circle's normalized longitude.
 * @param fraction Fraction of a full turn.
 * @return Position in four quadratic quarters.
 */
double Longitude(double fraction) {
    const double quadrant = std::floor(4. * fraction);
    const double local    = 4. * fraction - quadrant;
    const double a = std::sin(local * kTurn / 8.), b = std::sin((1. - local) * kTurn / 8.);
    return (quadrant + a / (a + b)) * .25;
}

/**
 * @brief Returns empty streams on any packing or topology failure.
 * @param status Failure class.
 * @return Failed render mesh.
 */
RenderMesh Failure(MeshStatus status) {
    RenderMesh mesh;
    mesh.status_ = status;
    return mesh;
}

}

/**
 * @brief Uses common radial planes so adjacent bands share identical packed positions.
 * @details Every section of the bevel is a scaled copy of its wall rail. Both
 * the surface and chord endpoints can deviate from a circular section by the
 * certified wall gap. Two gaps plus circular sag and packing bound the display error.
 * @param shell Verified local stock.
 * @param tolerance Maximum total spatial error.
 * @param origin Render origin.
 * @return Audited welded triangles or an empty failure.
 */
RenderMesh PeriodicTurn::RimMesh(const Boundary& shell, double tolerance, const Point& origin)
    const {
    const auto&  g      = *shell.geometry_;
    const double radius = stock_.x, height = stock_.y;
    const double packing =
        std::numeric_limits<float>::epsilon() *
        glm::length(glm::abs(origin) + Point(radius + g.gap_, radius + g.gap_, height));
    const double fixed = packing + 2. * g.gap_;
    if (!(tolerance > fixed && std::isfinite(tolerance))) {
        return Failure(MeshStatus::PRECISION);
    }
    const auto rings = Index(shell.vertices_.size());
    const auto count = std::max<std::size_t>(8, Intervals(radius, kTurn, tolerance - fixed));
    if (count > TessellationOptions{}.max_triangles_ / (2 * rings)) {
        return Failure(MeshStatus::BUDGET);
    }
    const Index n = Index(count), stride = n + 1;
    const Index wall     = stock_.z > 0.;
    const Index wallFace = stock_.w > 0.;
    const Index base = wallFace ? 0 : 2, top = wallFace ? 2 : 1;
    const Index vertices = 2 * rings * stride;
    RenderMesh  mesh;
    mesh.origin_    = origin;
    mesh.deviation_ = fixed + Sag(radius, kTurn / n);
    if (!(mesh.deviation_ <= tolerance)) {
        return Failure(MeshStatus::PRECISION);
    }
    mesh.positions_.resize(vertices);
    mesh.normals_.resize(vertices);
    mesh.uvs_.resize(vertices);
    mesh.weld_.resize(vertices);
    mesh.triangles_.reserve(2 * rings * n);
    mesh.triangle_faces_.reserve(2 * rings * n);

    const auto triangle = [&](Index a, Index b, Index c, Index face) {
        mesh.triangles_.emplace_back(a, b, c);
        mesh.triangle_faces_.push_back(face);
    };
    std::array<std::size_t, 2> cursor{};
    for (Index j = 0; j <= n; ++j) {
        const double          f     = double(j) / n;
        const double          angle = j == n ? 0. : kTurn * f;
        const Point           ray{std::cos(angle), std::sin(angle), 0.};
        std::array<Point, 4>  points{};
        std::array<double, 2> parameters{};
        for (bool high : {false, true}) {
            const Index ring  = high ? wall + 1 : wall;
            const auto& curve = *g.curves_[2 * ring];
            if ((high ? stock_.w : stock_.z) == 0.) {
                points[ring] = radius * ray + Point(0., 0., high ? height : 0.);
                continue;
            }
            const double t   = j == 0   ? 0.
                               : j == n ? curve.Space().Range().y
                                        : RailZone::Station(curve, ray, cursor[high]);
            const Index  cap = high ? rings - 1 : 0;
            const auto   p   = curve.Point(t);
            const auto   q   = g.curves_[2 * cap]->Point(t);
            if (!p || !q ||
                !(glm::distance(*p, Point(radius * ray.x, radius * ray.y, p->z)) <= g.gap_)) {
                return Failure(MeshStatus::PRECISION);
            }
            points[ring]     = *p;
            points[cap]      = *q;
            parameters[high] = t;
        }
        for (Index band = 0; band + 1 < rings; ++band) {
            const Index  face    = band == wall ? wallFace : band < wall ? 3 : rings;
            const auto&  surface = g.surfaces_[face];
            const auto   range   = surface.ControlNet()->basis_[0].Range();
            const double u       = band == wall ? Longitude(f) * range.y : parameters[band > wall];
            const Index  a = 2 * band * stride + j, b = a + stride;
            for (Index k = 0; k < 2; ++k) {
                const Index  i = a + k * stride, ring = band + k;
                const double v      = band == wall ? points[ring].z : double(k);
                const auto   jet    = surface.Jet(u, v, 1);
                const auto   normal = jet ? jet->Normal() : std::nullopt;
                if (!normal) {
                    return Failure(MeshStatus::SINGULAR);
                }
                mesh.positions_[i] = points[ring] - origin;
                mesh.normals_[i]   = *normal;
                mesh.uvs_[i]       = {u / range.y, band == wall ? v / height : v};
                mesh.weld_[i]      = ring * n + j % n;
            }
            if (j < n) {
                triangle(a, a + 1, b, face);
                triangle(a + 1, b + 1, b, face);
            }
        }
    }
    for (bool high : {false, true}) {
        const Index face = high ? top : base, ring = high ? rings - 1 : 0;
        const Index offset = (2 * rings - 2 + high) * stride, center = offset + n;
        const auto& plane = std::get<PlaneForm>(*g.surfaces_[face].Form());
        const Point middle{0., 0., high ? height : 0.};
        const Index source = high ? (2 * rings - 3) * stride : 0;
        for (Index j = 0; j <= n; ++j) {
            const Index i      = offset + j;
            mesh.positions_[i] = j == n ? glm::vec3(middle - origin) : mesh.positions_[source + j];
            mesh.normals_[i]   = {0.f, 0.f, high ? 1.f : -1.f};
            const auto delta   = Point(mesh.positions_[i]) + origin - plane.origin_;
            mesh.uvs_[i]       = {
                glm::dot(delta, plane.du_) / glm::dot(plane.du_, plane.du_),
                glm::dot(delta, plane.dv_) / glm::dot(plane.dv_, plane.dv_)};
            mesh.weld_[i] = j == n ? rings * n + high : ring * n + j;
            if (j < n) {
                const Index next = offset + (j + 1) % n;
                triangle(center, high ? i : next, high ? next : i, face);
            }
        }
    }
    if (!AuditPackedShell(mesh, rings * n + 2)) {
        return Failure(MeshStatus::TOPOLOGY);
    }
    mesh.status_ = MeshStatus::SUCCESS;
    return mesh;
}

}
