/**
 * @file solid-g2-corner-compare.cc
 * @brief Checks native three-way corner incidence, parameterizations and boundary jets.
 */

#include "solid/blend/setback-box.h"
#include "solid/curve/parameter-map.h"
#include "solid/held/held-kernel.h"
#include "solid/runtime/work-scope.h"
#include "solid/topo/shell-audit.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <iomanip>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string_view>
#include <glm/geometric.hpp>

namespace {
using namespace XOS::TS::Solid;
using Point  = glm::dvec3;
using Travel = std::pair<Point, double>;
using Kernel = HeldKernel;

/**
 * @brief Checks a condition independently of the build mode.
 * @param pass Required invariant.
 * @param reason Failed invariant.
 */
void Require(bool pass, const char* reason) {
    if (!pass) {
        throw std::runtime_error(reason);
    }
}

/**
 * @brief Verifies the original topology, incidence, volume and every supporting patch.
 * @param body Held result.
 * @param curvature Expected curvature law for the edge sections.
 */
void Check(const Body& body, bool curvature) {
    const auto& shell = body.Shell();
    Require(shell.IsClosedManifold() && body.Check(CheckLevel::ALL) && shell.geometry_, "body");
    Require(
        shell.faces_.size() == 15 && shell.edges_.size() == 36 && shell.vertices_.size() == 23,
        "incidence");
    Require(body.Volume() > 0. && body.Area() > 0., "mass");
    unsigned walls = 0, patches = 0;
    for (const auto& surface : shell.geometry_->surfaces_) {
        const auto* net = surface.ControlNet();
        if (!net) {
            continue;
        }
        const auto u = net->basis_[0].Degree(), v = net->basis_[1].Degree();
        if (u == v && u == (curvature ? 6u : 4u)) {
            ++patches;
        } else if (u == (curvature ? 5u : 2u) && v == (curvature ? 3u : 1u)) {
            ++walls;
        }
    }
    Require(patches == 6 && walls == 3, "cap or section degree");
}

/**
 * @brief Inspects the welded display fans and rejects intersections between unrelated triangles.
 * @param body Checked solid.
 */
void CheckDisplay(const Body& body) {
    const auto mesh = body.Triangulate(.05);
    Require(
        mesh && mesh.positions_.size() == mesh.weld_.size() && !mesh.triangles_.empty(),
        "display mesh");
    std::vector<unsigned> map(mesh.weld_.size());
    std::vector<Point>    points;
    for (unsigned i = 0; i < map.size(); ++i) {
        const auto id = mesh.weld_[i];
        Require(
            id <= i && mesh.weld_[id] == id && mesh.positions_[i] == mesh.positions_[id], "weld");
        if (i == id) {
            map[i] = unsigned(points.size());
            points.emplace_back(mesh.positions_[i]);
        } else {
            map[i] = map[id];
        }
    }
    auto   triangles = mesh.triangles_;
    double volume    = 0.;
    for (auto& t : triangles) {
        t = {map.at(t.x), map.at(t.y), map.at(t.z)};
        volume += glm::dot(points.at(t.x), glm::cross(points.at(t.y), points.at(t.z)));
    }
    Require(volume > 0. && Detail::ClosedTriangleFans(points.size(), triangles), "display fans");
    Require(Detail::SeparatedShell(points, triangles, {}, 0.), "display intersections");
}

/**
 * @brief Keeps near-coincident affine proof cuts without admitting a narrow geometric defect.
 */
void CheckCrossings() {
    const auto   edge = Curve::Line({0., 0., 0.}, {1., 0., 0.}).value();
    const double b = .5 + 1.e-12, c = .5 + 2.e-12;
    const auto   basis = Basis::Adopt(1, {0., 0., .5, b, c, 1., 1.}).value();
    for (bool reverse : {false, true}) {
        for (double y : {0., .01}) {
            const auto boundary = Curve::FromEuclidean(
                                      basis,
                                      {
                                          {0., 0., 0., 1.},
                                          {.5, 0., 0., 1.},
                                          { b,  y, 0., 1.},
                                          { c, 0., 0., 1.},
                                          {1., 0., 0., 1.}
            })
                                      .value();
            const auto map = MatchBoundary(edge, reverse ? boundary.Reversed() : boundary, reverse);
            if (y == 0.) {
                Require(map && map.nodes_.size() == 2 && map.gap_ < 1.e-6, "affine split");
            } else {
                Require(!map, "concealed defect");
            }
        }
    }
}

/**
 * @brief Checks default travel, selection order, rejection, cancellation and source immutability.
 */
void Smoke() {
    CheckCrossings();
    const auto           source = Kernel::Hold(Box({60., 40., 20.})).value();
    const Point          vertex{60., 0., 0.};
    std::array<Point, 3> picks{
        {{30., 0., 0.}, {60., 20., 0.}, {60., 0., 10.}}
    };
    const std::array<Travel, 2> travel{
        {{vertex, 8.}, {vertex, 7.5}}
    };
    const auto before = source.Native().Shell().vertices_;
    for (bool curvature : {false, true}) {
        const auto body = Kernel::FilletG2Corners(source, picks, 5., {}, curvature);
        Require(body.has_value(), curvature ? "quintic omitted" : "circular omitted");
        Check(body->Native(), curvature);
        CheckDisplay(body->Native());
        std::reverse(picks.begin(), picks.end());
        const auto reordered = Kernel::FilletG2Corners(source, picks, 5., travel, curvature);
        Require(
            reordered && reordered->Native().Volume() == body->Native().Volume(),
            "last travel or pick order");
        const std::array tooShort{
            Travel{vertex, 4.}
        };
        const std::array missed{
            Travel{Point{30., 20., 10.}, 8.}
        };
        Require(!Kernel::FilletG2Corners(source, picks, 5., tooShort, curvature), "short setback");
        Require(
            !Kernel::FilletG2Corners(source, picks, 5., missed, curvature), "unselected vertex");

        const auto single = std::span(picks).first(1);
        const auto plain =
            curvature ? Kernel::FilletG2(source, single, 5.) : Kernel::Fillet(source, single, 5.);
        const auto singleResult = Kernel::FilletG2Corners(source, single, 5., travel, curvature);
        Require(
            singleResult && plain && plain->Native().Volume() == singleResult->Native().Volume(),
            "ordinary selection");
    }
    const double nan = std::numeric_limits<double>::quiet_NaN();
    Require(!Kernel::FilletG2Corners(source, picks, nan), "invalid radius");
    const std::array invalid{
        Travel{vertex, nan}
    };
    Require(!Kernel::FilletG2Corners(source, picks, 5., invalid), "invalid travel");
    Require(!Kernel::FilletG2Corners(source, {}, 5.), "empty selection");
    Require(
        !Kernel::FilletG2Corners(source, std::array{picks[0], picks[0], picks[1]}, 5.),
        "duplicate edge");
    Require(
        source.Native().Shell().vertices_ == before && !source.Native().Shell().geometry_,
        "input mutation");
    CancelToken token;
    token.Cancel();
    const WorkScope scope(token);
    Require(!Kernel::FilletG2Corners(source, picks, 5.), "cancel");
}

/**
 * @brief Writes every cap control, a parameter grid and second-order boundary derivatives.
 * @param s Native cap surface.
 */
void Patch(const Surface& s) {
    const auto* net = s.ControlNet();
    if (!net || net->basis_[0].Degree() != net->basis_[1].Degree()) {
        return;
    }
    const auto u = net->basis_[0].Count(), v = net->basis_[1].Count();
    std::cout << ' ' << net->basis_[0].Degree() << ' ' << u << ' ' << v;
    for (const auto& basis : net->basis_) {
        for (const auto t : basis.Knots()) {
            std::cout << ' ' << t;
        }
    }
    for (std::size_t i = 0; i < u; ++i) {
        for (std::size_t j = 0; j < v; ++j) {
            const auto p = net->controls_[j * u + i];
            std::cout << ' ' << p.x << ' ' << p.y << ' ' << p.z << ' ' << p.w;
        }
    }
    for (unsigned i = 0; i <= 8; ++i) {
        for (unsigned j = 0; j <= 8; ++j) {
            const auto p = s.Point(i / 8., j / 8.).value();
            std::cout << ' ' << p.x << ' ' << p.y << ' ' << p.z;
        }
    }
    for (unsigned side = 0; side < 4; ++side) {
        for (double t : {.35, .5, .65}) {
            const auto fixed = double(side % 2);
            const auto jet   = side < 2 ? s.Jet(t, fixed) : s.Jet(fixed, t);
            Require(jet.has_value(), "cap derivatives");
            for (const auto& d : {jet->du_, jet->dv_, jet->duu_, jet->duv_, jet->dvv_}) {
                std::cout << ' ' << d.x << ' ' << d.y << ' ' << d.z;
            }
        }
    }
}

/**
 * @brief Reads the same physical box, corner and section request as NVIDIA.
 * @return Zero for a complete test stream.
 */
int Compare() {
    std::cout << std::setprecision(17);
    Point    size;
    unsigned code, curvature;
    double   radius, distance;
    while (std::cin >> size.x >> size.y >> size.z >> code >> radius >> distance >> curvature) {
        const auto  stock = Kernel::Hold(Box(size)).value();
        const Point p{code & 1 ? size.x : 0., code & 2 ? size.y : 0., code & 4 ? size.z : 0.};
        std::array<Point, 3> picks{p, p, p};
        for (int i = 0; i < 3; ++i) {
            picks[i][i] = .5 * size[i];
        }
        const std::array request{
            Travel{p, distance}
        };
        const auto out = Kernel::FilletG2Corners(stock, picks, radius, request, curvature != 0);
        if (!out) {
            const auto caps =
                Detail::CornerSurfaces(p, size - 2. * p, radius, distance, curvature != 0);
            if (caps) {
                std::cout << "surfaces";
                for (const auto& s : *caps) {
                    Patch(s);
                }
                std::cout << '\n';
            } else {
                std::cout << "rejected\n";
            }
            continue;
        }
        const auto& body  = out->Native();
        const auto& shell = body.Shell();
        Check(body, curvature != 0);
        std::cout << "ok 1 " << shell.vertices_.size() << ' ' << shell.edges_.size() << ' '
                  << shell.faces_.size() << ' ' << body.Volume() << ' ' << body.Area() << " 6";
        for (const auto v : shell.vertices_) {
            std::cout << ' ' << v.x << ' ' << v.y << ' ' << v.z;
        }
        for (const auto& s : shell.geometry_->surfaces_) {
            Patch(s);
        }
        std::cout << '\n';
    }
    return std::cin.eof() ? 0 : 1;
}
}

/**
 * @brief Runs the corner regression suite or exports results for the original comparison.
 * @param argc Number of arguments.
 * @param argv Optional comparison mode.
 * @return Zero after all requested checks.
 */
int main(int argc, char** argv) {
    if (argc == 2 && std::string_view(argv[1]) == "--compare") {
        return Compare();
    }
    Smoke();
    std::cout << "corner checks passed\n";
}
