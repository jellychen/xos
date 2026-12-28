/**
 * @file planar-seam-check.cc
 * @brief Checks coplanar spline partitions with exact strip integrals and welded meshes.
 */

#include "solid/topo/body.h"

#include <algorithm>
#include <array>
#include <iostream>
#include <stdexcept>
#include <glm/geometric.hpp>

namespace {
using namespace XOS::TS::Solid;
using Point = glm::dvec3;

/**
 * @brief Checks a release-mode invariant.
 * @param ok Required result.
 * @param message Failure label.
 */
void Require(bool ok, const char* message) {
    if (!ok) {
        throw std::runtime_error(message);
    }
}

/**
 * @brief Verifies both orientations of an exact knife curve with linear X parameter.
 * @param vertices Stock and seam endpoints.
 * @param faces Coplanar faces and five unmodified faces.
 * @param degree Polynomial degree.
 * @param heights Euclidean Y ordinates including both endpoints.
 * @param valid Whether the seam lies strictly inside the top perimeter.
 */
void Check(
    const std::vector<Point>&       vertices,
    const std::vector<TrimmedFace>& faces,
    unsigned                        degree,
    std::vector<double>             heights,
    bool                            valid) {
    const auto              space = Basis::Uniform(degree, heights.size()).value();
    const auto              knots = space.Knots();
    std::vector<glm::dvec4> poles;
    double                  area = 800.;
    for (unsigned i = 0; i < heights.size(); ++i) {
        double t = 0.;
        for (unsigned j = 1; j <= degree; ++j) {
            t += knots[i + j];
        }
        poles.emplace_back(-20. + 40. * t / degree, heights[i], 20., 1.);
        area += 40. * heights[i] * (knots[i + degree + 1] - knots[i]) / (degree + 1);
    }
    for (bool reverse : {false, true}) {
        if (reverse) {
            std::ranges::reverse(poles);
        }
        const auto curve          = Curve::FromEuclidean(space, poles).value();
        const auto verticesOnEdge = reverse ? glm::uvec2(9, 8) : glm::uvec2(8, 9);
        const auto body           = Body::FromPatches(
            vertices,
            faces,
            std::array{
                CurveEdge{verticesOnEdge, curve}
        });
        if (!valid) {
            Require(!body, "escaped perimeter");
            continue;
        }
        Require(
            body && body.Shell().faces_.size() == 7 && body.Shell().IsClosedManifold() &&
                body.Check(CheckLevel::ALL),
            "seam closure");
        Require(
            std::abs(body.Volume() - 64000.) < 1.e-7 && std::abs(body.Area() - 9600.) < 1.e-8 &&
                glm::length(body.Centroid()) < 1.e-10,
            "stock mass");
        Require(
            std::abs(body.FaceArea(5).value() - area) < 1.e-8 &&
                std::abs(body.FaceArea(6).value() - (1600. - area)) < 1.e-8,
            "strip integral");
        unsigned curves = 0;
        for (const auto& trim : body.Shell().geometry_->curves_) {
            if (trim) {
                ++curves;
                Require(
                    trim->Space().Degree() == degree &&
                        std::ranges::equal(trim->Controls(), curve.Controls()),
                    "trim fidelity");
            }
        }
        Require(curves == 1, "shared edge count");
        for (double tolerance : {.4, .01, .001}) {
            const auto mesh = body.Triangulate(tolerance);
            Require(mesh && mesh.deviation_ <= tolerance, "seam tessellation");
            double volume = 0.;
            for (const auto tri : mesh.triangles_) {
                const Point a(mesh.positions_[tri.x]), b(mesh.positions_[tri.y]),
                    c(mesh.positions_[tri.z]);
                volume += glm::dot(a, glm::cross(b, c)) / 6.;
            }
            Require(std::abs(volume - 64000.) < 1.e-6, "mesh volume");
        }
    }
}
}

/**
 * @brief Exercises quadratic, cubic and multispan cuts and invalid exits.
 * @return Zero for exact, closed partitions.
 */
int main() {
    const std::vector<Point> p{
        {-20, -20, -20},
        { 20, -20, -20},
        { 20,  20, -20},
        {-20,  20, -20},
        {-20, -20,  20},
        { 20, -20,  20},
        { 20,  20,  20},
        {-20,  20,  20},
        {-20,   0,  20},
        { 20,   0,  20}
    };
    const std::vector<PlanarFace> rings = {
        {{0, 3, 2, 1}},
        {{0, 1, 5, 4}},
        {{1, 2, 6, 9, 5}},
        {{2, 3, 7, 6}},
        {{3, 0, 4, 8, 7}},
        {{4, 5, 9, 8}},
        {{8, 9, 6, 7}}};
    const auto               stock = Body::FromFaces(p, rings);
    std::vector<TrimmedFace> faces;
    for (unsigned i = 0; i < rings.size(); ++i) {
        auto& face    = faces.emplace_back();
        face.surface_ = Surface::Plane(stock.Shell().faces_[i].plane_);
        face.outer_   = rings[i].outer_;
    }
    Require(bool(Body::FromPatches(p, faces)), "straight stock");
    for (double y : {0., 4., 12., -12., 30., -30., 39., 50., -50., 40.}) {
        Check(p, faces, 2, {0., y, 0.}, std::abs(y) < 40.);
    }
    Check(p, faces, 3, {0., 15., -8., 0.}, true);
    Check(p, faces, 3, {0., -16., 11., -13., 8., 0.}, true);
    Check(p, faces, 2, {0., 4., 12., -9., 0.}, true);
    Check(p, faces, 3, {0., 50., 50., 0.}, false);
    Check(p, faces, 3, {0., 0., 65., 65., 0., 0.}, false);
    std::cout << "planar seams passed\n";
}
