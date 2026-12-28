/**
 * @file manifold-soup-check.cc
 * @brief Verifies welded conversion, aperture topology, mass and contact rejection.
 */

#include "solid/mesh/manifold-soup.h"
#include "solid/blend/blend.h"
#include "solid/io/geometry.h"
#include "solid/runtime/work-scope.h"
#include "soup/soup.h"
#include "tessellation/quad-split.h"

#include <array>
#include <bit>
#include <iomanip>
#include <iostream>
#include <stdexcept>
#include <map>
#include <glm/geometric.hpp>

namespace {
using namespace XOS::TS::Solid;
using Point = glm::dvec3;

/**
 * @brief Checks invariants in release mode.
 * @param pass Required condition.
 * @param message Reproduction label.
 */
void Require(bool pass, const char* message) {
    if (!pass) {
        throw std::runtime_error(message);
    }
}

/**
 * @brief Rebuilds edge incidence and measures the actual editable triangulation.
 * @param name Fixture label.
 * @param soup Detached result.
 * @param expected Analytic volume.
 * @param euler Expected Euler characteristic.
 * @param tolerance Relative volume limit.
 */
void Check(
    const char*                           name,
    const std::shared_ptr<XOS::TS::Soup>& soup,
    double                                expected,
    int                                   euler,
    double                                tolerance = 1.e-9) {
    Require(soup && soup->IsManifoldSurface(true), name);
    const auto*                                       p        = soup->Vertices().Data();
    const auto                                        faces    = soup->FacesVerticesCount().Count();
    const auto                                        vertices = soup->Vertices().Count();
    std::map<std::pair<unsigned, unsigned>, unsigned> edges;
    double                                            volume = 0.;
    unsigned                                          quads  = 0;
    for (unsigned i = 0; i < faces; ++i) {
        const auto* loop = soup->FacesIndices().Data() + soup->FacesVerticesStart()[i];
        const auto  n    = soup->FacesVerticesCount()[i];
        Require(n == 3 || n == 4, "face size");
        for (unsigned k = 0; k < n; ++k) {
            ++edges[{loop[k], loop[(k + 1) % n]}];
        }
        unsigned split[6];
        if (n == 4) {
            ++quads;
            Require(
                XOS::TS::Detail::SplitQuad(
                    p[loop[0]], p[loop[1]], p[loop[2]], p[loop[3]], loop, split) == 6,
                "quad");
            loop = split;
        }
        for (unsigned j = 0; j < (n == 4 ? 6u : 3u); j += 3) {
            const Point a(p[loop[j]]), b(p[loop[j + 1]]), c(p[loop[j + 2]]);
            const auto  normal = glm::cross(b - a, c - a);
            Require(glm::length(normal) > 0., "collapsed triangle");
            volume += glm::dot(a, normal) / 6.;
        }
    }
    for (const auto& [edge, count] : edges) {
        Require(count == 1 && edges.contains({edge.second, edge.first}), "twin");
    }
    Require(int(vertices + faces) - int(edges.size() / 2) == euler, "Euler");
    Require(std::abs(volume - expected) <= tolerance * expected, "volume");
    Require(quads > 0, "no quads");
    std::uint64_t signature = 14695981039346656037ull;
    const auto    mix = [&](unsigned value) { signature = (signature ^ value) * 1099511628211ull; };
    for (unsigned i = 0; i < vertices; ++i) {
        for (int k = 0; k < 3; ++k) {
            mix(std::bit_cast<unsigned>(p[i][k]));
        }
    }
    for (std::size_t i = 0; i < soup->FacesIndices().Count(); ++i) {
        mix(soup->FacesIndices()[i]);
    }
    std::cout << std::setprecision(16) << name << ',' << vertices << ',' << quads << ','
              << faces - quads << ',' << volume << ',' << signature << '\n';
}
}

/**
 * @brief Exercises exact forms, a through hole and multiple independent shells.
 * @return Zero when all checks pass.
 */
int main() {
    const auto box   = Box(Point(40.), Point(-20.));
    const auto prism = Extrude(
        Region{
            {{-10, -10}, {10, -10}, {10, 10}, {-10, 10}},
            {{{-4, -4}, {-4, 4}, {4, 4}, {4, -4}}}
    },
        8.);
    const auto cylinder = Cylinder(5., 12.);
    const auto sphere   = Ball({}, 5.);
    const auto fillet   = Fillet(box, 0, 5.);
    const auto cube     = MakeManifoldSoup(box);
    std::cout << "shape,vertices,quads,triangles,volume,signature\n";
    Check("box", cube, 64000., 2);
    Require(
        cube->FacesVerticesCount().Count() == 6 && cube->Vertices().Count() == 8, "box pairing");
    Check("hole", MakeManifoldSoup(prism), 2688., 0);
    Check("cylinder", MakeManifoldSoup(cylinder), cylinder.Volume(), 2, .002);
    Check("sphere", MakeManifoldSoup(sphere), sphere.Volume(), 2, .002);
    Check("fillet", MakeManifoldSoup(fillet), fillet.Volume(), 2, .002);
    for (unsigned edge = 0; edge < 12; ++edge) {
        const auto  original = Fillet(box, edge, 5.);
        std::string step;
        Require(SaveGeometry(original, GeometryFormat::STEP, step), "save STEP");
        const auto reopened = LoadGeometry(step, GeometryFormat::STEP);
        Require(reopened.bodies_.size() == 1, "load STEP");
        Check(
            ("STEP-" + std::to_string(edge)).c_str(),
            MakeManifoldSoup(reopened.bodies_[0]),
            original.Volume(),
            2,
            .002);
    }
    const auto shifted = Box(Point(3., 7., 8.), Point(-315., 55., .5));
    Check("translated", MakeManifoldSoup(shifted), 168., 2);
    Require(!MakeManifoldSoup(Box(Point(1.), Point(1.e12))), "packing precision");
    const auto unit = Box(Point(1.));
    Check("insert", MakeManifoldSoup(std::array{prism, unit}), 2689., 2);
    Check("two", MakeManifoldSoup(std::array{box, Box(Point(1.), Point(21.))}), 64001., 4);
    Require(!MakeManifoldSoup(Body{}) && !MakeManifoldSoup(std::span<const Body>{}), "empty");
    Require(!MakeManifoldSoup(std::array{box, unit}), "nested material");
    for (const auto origin :
         {Point(0.),
          Point(1., 0., 0.),
          Point(1., 1., 0.),
          Point(1.),
          Point(.5),
          Point(1., .25, .25)}) {
        Require(!MakeManifoldSoup(std::array{unit, Box(Point(1.), origin)}), "contact");
    }
    std::stop_source source;
    source.request_stop();
    Require(!MakeManifoldSoup(box, source.get_token()), "stop");
    {
        WorkScope cancelled(CancelToken::AfterPolls(3));
        Require(!MakeManifoldSoup(sphere), "mid-job cancellation");
    }
    Require(box.Volume() == 64000. && MakeManifoldSoup(box), "scope restoration");
}
