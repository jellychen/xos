/**
 * @file solid-setback-compare.cc
 * @brief Exercises the held setback API and emits exact shell and patch observations.
 */

#include "solid/blend/setback.h"
#include "solid/blend/setback-fit.h"
#include "solid/held/held-kernel.h"
#include "solid/historical/body-history.h"
#include "solid/runtime/work-scope.h"
#include "solid/topo/shell-audit.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <iomanip>
#include <iostream>
#include <limits>
#include <numbers>
#include <stdexcept>
#include <string_view>
#include <glm/geometric.hpp>

namespace {
using namespace XOS::TS::Solid;
using Point  = glm::dvec3;
using Pick   = std::pair<Point, double>;
using Kernel = HeldKernel;

/**
 * @brief Keeps checks active in optimized builds.
 * @param pass Required invariant.
 * @param reason Failure description.
 */
void Require(bool pass, const char* reason) {
    if (!pass) {
        throw std::runtime_error(reason);
    }
}

/**
 * @brief Tests welded triangle fans and nonincident triangle separation independently.
 * @param mesh Public display mesh, including seam duplicates.
 */
void CheckMesh(const RenderMesh& mesh) {
    Require(
        mesh && !mesh.triangles_.empty() && mesh.weld_.size() == mesh.positions_.size(), "mesh");
    std::vector<unsigned> indices(mesh.weld_.size());
    std::vector<Point>    points;
    for (unsigned i = 0; i < mesh.weld_.size(); ++i) {
        const auto w = mesh.weld_[i];
        Require(w <= i && mesh.weld_[w] == w && mesh.positions_[w] == mesh.positions_[i], "weld");
        if (w == i) {
            indices[w] = points.size();
            points.emplace_back(mesh.positions_[w]);
        }
        indices[i] = indices[w];
    }
    auto   triangles = mesh.triangles_;
    double volume    = 0.;
    for (auto& t : triangles) {
        t = {indices.at(t.x), indices.at(t.y), indices.at(t.z)};
        volume += glm::dot(points.at(t.x), glm::cross(points.at(t.y), points.at(t.z)));
    }
    Require(volume > 0. && triangles.size() + 4 == 2 * points.size(), "oriented sphere");
    Require(Detail::ClosedTriangleFans(points.size(), triangles), "display fans");
    Require(Detail::SeparatedShell(points, triangles, {}, 0.), "display intersections");
}

/**
 * @brief Checks the intermediate curves entering SMLib N_FillNSidedHole.
 * @details The 60 x 40 x 20, corner 1, radius 5, travel 8 capture uses boundary 1.
 * The projected field is sampled before NLib turns it to face the interior.
 */
void CheckBoundaryFit() {
    const auto arc =
        Curve::FromEuclidean(
            Basis::Uniform(2).value(),
            {
                {60., 8., 5.,                       1.},
                {60., 8., 0., std::numbers::sqrt2 * .5},
                {55., 8., 0.,                       1.}
    })
            .value();
    const auto fit =
        Detail::FitSetback(arc, {0., .5, .5}, {-.5, .5, 0.}, {0., 1., 0.}, false).value();
    Require(std::abs(fit.domain_ - 7.85397558940377) < 1.e-11, "native parameter domain");
    Require(
        fit.curve_.Space().Degree() == 3 && fit.field_.Space().Degree() == 3,
        "nonrational cubic fits");
    constexpr std::array spans{
        9, 13, 21, 25, 33, 37, 45, 49, 53, 58, 64, 70, 74, 82, 86, 94, 98, 106, 110};
    const auto rim   = fit.curve_.Space().Knots();
    const auto field = fit.field_.Space().Knots();
    Require(
        rim.size() == spans.size() + 8 && field.size() == 3 * spans.size() + 8,
        "adaptive knot counts");
    for (unsigned i = 0; i < spans.size(); ++i) {
        const double t = spans[i] / 119.;
        Require(std::abs(rim[i + 4] - t) < 1.e-12, "inherited sample");
        for (unsigned j = 0; j < 3; ++j) {
            Require(std::abs(field[4 + 3 * i + j] - t) < 1.e-12, "Hermite span");
        }
    }
    const std::array positions{
        Point(59.6489274536, 8., 3.15952277197),
        Point(58.5355311629, 8., 1.46446935277),
        Point(56.840477228, 8., .351072546387)};
    const std::array directions{
        Point(.136137497109, .5, .343883136436),
        Point(-1.20996206586e-6, .5, 1.39652957788e-6),
        Point(-.343883135442, .5, -.13613749775)};
    for (unsigned i = 0; i < positions.size(); ++i) {
        const auto t = .25 * (i + 1);
        Require(glm::distance(fit.curve_.Point(t).value(), positions[i]) < 1.e-9, "rim fit");
        Require(
            glm::distance(fit.field_.Point(t).value(), directions[i]) < 1.e-8, "projected field");
    }
}

/**
 * @brief Compares immutable snapshots before and after cancellation and undo.
 */
void SelfTest() {
    CheckBoundaryFit();
    const auto           stock    = Kernel::Hold(Box({60., 40., 20.})).value();
    const auto&          source   = stock.Native();
    const auto           original = source.Triangulate();
    const Point          vertex{60., 0., 0.};
    std::array<Point, 3> picks{
        {{30., 0., 0.}, {60., 20., 0.}, {60., 0., 10.}}
    };
    std::array<Pick, 1> cuts{{{vertex, 8.}}};
    const auto          edit   = [&]() { return Kernel::FilletSetback(stock, picks, 5., cuts); };
    const auto          result = edit().value();
    Require(result.Native().Shell().faces_.size() == 15, "six-sided corner");
    for (const auto& surface : result.Native().Shell().geometry_->surfaces_) {
        const auto* net = surface.ControlNet();
        if (net && net->basis_[0].Degree() == 4 && net->basis_[1].Degree() == 4) {
            for (const auto& basis : net->basis_) {
                Require(basis.Count() > 23, "adaptive Coons basis");
            }
        }
    }
    const auto direct = FilletSetback(source, picks, 5., cuts);
    Require(
        direct && direct.Check() && direct.Shell().vertices_ == result.Native().Shell().vertices_ &&
            direct.Volume() == result.Native().Volume() && direct.Area() == result.Native().Area(),
        "body entry");
    CheckMesh(result.Native().Triangulate(.05));
    const auto regular = Kernel::Fillet(stock, picks, 5.).value();
    const auto empty   = Kernel::FilletSetback(stock, picks, 5., {}).value();
    Require(
        regular.Native().Shell().vertices_ == empty.Native().Shell().vertices_ &&
            regular.Native().Volume() == empty.Native().Volume(),
        "empty setback list");
    std::reverse(picks.begin(), picks.end());
    const auto reversed = edit().value();
    Require(
        result.Native().Shell().vertices_ == reversed.Native().Shell().vertices_ &&
            result.Native().Volume() == reversed.Native().Volume(),
        "pick permutation");
    for (const auto fuel : {0u, 3u, 6u}) {
        const auto      token = CancelToken::AfterPolls(fuel);
        const WorkScope scope(token);
        Require(!edit(), "cancelled");
    }
    const double nan = std::numeric_limits<double>::quiet_NaN();
    for (const auto travel : {nan, -1., 4., 5., 20., 1.e9}) {
        cuts.front().second = travel;
        Require(!edit(), "invalid travel");
    }
    cuts.front() = {Point(0.), 8.};
    Require(!edit(), "wrong vertex");
    cuts.front() = {vertex, 8.};
    Require(!Kernel::FilletSetback(stock, picks, nan, cuts), "invalid radius");
    Require(
        !Kernel::FilletSetback(stock, picks, 5., std::array{cuts[0], cuts[0]}), "duplicate corner");
    picks[0] = picks[1];
    Require(!edit(), "duplicate edge");
    picks[0] = Point(nan);
    Require(!edit(), "invalid pick");
    Require(
        source.Check() && source.Volume() == 48000. && !source.Shell().geometry_,
        "source mutation");
    BodyHistory history;
    Require(history.Commit(source) && history.Commit(result.Native()) && history.Undo(), "undo");
    Require(
        &history.Current().Shell() == &source.Shell() &&
            history.Current().Triangulate().positions_ == original.positions_,
        "source recovery");
    Require(history.Redo() && &history.Current().Shell() == &result.Native().Shell(), "redo");
}

/**
 * @brief Emits native vertices and uniformly sampled corner support points.
 * @param body Accepted candidate.
 * @param stopped Whether nonzero travel was requested.
 */
void Report(const Body& body, bool stopped) {
    const auto& shell = body.Shell();
    Require(
        shell.IsClosedManifold() && body.Check(CheckLevel::ALL) && shell.geometry_, "exact shell");
    Require(
        shell.vertices_.size() == (stopped ? 23u : 13u) &&
            shell.edges_.size() == (stopped ? 36u : 21u) &&
            shell.faces_.size() == (stopped ? 15u : 10u),
        "incidence");
    Require(body.Volume() > 0. && body.Area() > 0., "mass");
    std::cout << " 1 " << shell.vertices_.size() << " " << shell.edges_.size() << " "
              << shell.faces_.size() << " " << body.Volume() << " " << body.Area();
    for (auto p : shell.vertices_) {
        std::cout << " " << p.x << " " << p.y << " " << p.z;
    }
    unsigned corners = 0;
    for (const auto& surface : shell.geometry_->surfaces_) {
        const auto* net = surface.ControlNet();
        if (!net || net->basis_[0].Degree() != 4 || net->basis_[1].Degree() != 4) {
            continue;
        }
        ++corners;
        for (unsigned i = 0; i <= 8; ++i) {
            for (unsigned j = 0; j <= 8; ++j) {
                const auto jet = surface.Jet(i / 8., j / 8., 1).value();
                Require(glm::length(glm::cross(jet.du_, jet.dv_)) > 1.e-10, "collapsed patch");
                const auto p = jet.point_;
                std::cout << " " << p.x << " " << p.y << " " << p.z;
            }
        }
    }
    Require(corners == (stopped ? 6u : 0u), "quartic patches");
}
}

/**
 * @brief Reads the same dimensions, corner bits, radius and travel as setback-smlib.
 * @param argc Argument count.
 * @param argv Optional self-test selector.
 * @return Nonzero on malformed input or a failed invariant.
 */
int main(int argc, char** argv) {
    if (argc == 2 && std::string_view(argv[1]) == "--self-test") {
        SelfTest();
        return 0;
    }
    std::cout << std::setprecision(17);
    double   x, y, z, radius, travel;
    unsigned corner;
    while (std::cin >> x >> y >> z >> corner >> radius >> travel) {
        const Point vertex(corner & 1 ? x : 0., corner & 2 ? y : 0., corner & 4 ? z : 0.);
        const auto  stock = Kernel::Hold(Box({x, y, z})).value();
        const std::array<Point, 3> picks{
            {{x * .5, vertex.y, vertex.z},
             {vertex.x, y * .5, vertex.z},
             {vertex.x, vertex.y, z * .5}}
        };
        const auto start  = std::chrono::steady_clock::now();
        const auto result = Kernel::FilletSetback(
            stock,
            picks,
            radius,
            std::array{
                Pick{vertex, travel}
        });
        const auto time = std::chrono::steady_clock::now() - start;
        std::cout << std::chrono::duration<double, std::micro>(time).count() << " " << bool(result);
        if (result) {
            Report(result->Native(), travel > 0.);
        }
        std::cout << std::endl;
    }
    return std::cin.eof() ? 0 : 1;
}
