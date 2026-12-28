/**
 * @file solid-foot-compare.cc
 * @brief Compares square-ended foot blend bodies along concave planar joints.
 */

#include "solid/blend/foot-blend.h"
#include "solid/boolean/boolean.h"
#include "solid/construct/extrude.h"
#include "solid/construct/sweep-order.h"
#include "solid/historical/body-history.h"
#include "solid/runtime/work-scope.h"
#include "solid/topo/edge-pick.h"

#include <algorithm>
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
using Point = glm::dvec3;

/**
 * @brief Checks assertions in all build modes.
 * @param ok Required condition.
 * @param message Failure diagnostic.
 */
void Require(bool ok, const char* message) {
    if (!ok) {
        throw std::runtime_error(message);
    }
}

/**
 * @brief Checks that every welded triangle side has one opposing side.
 * @param body Checked solid.
 */
void Mesh(const Body& body) {
    const auto mesh = body.Triangulate(.04, {});
    Require(mesh && !mesh.triangles_.empty(), "missing triangles");
    std::vector<std::pair<unsigned, unsigned>> edges;
    edges.reserve(mesh.triangles_.size() * 3);
    for (const auto triangle : mesh.triangles_) {
        for (unsigned i = 0; i < 3; ++i) {
            const auto a = mesh.weld_.at(triangle[i]), b = mesh.weld_.at(triangle[(i + 1) % 3]);
            Require(a != b, "collapsed triangle");
            edges.emplace_back(a, b);
        }
    }
    std::ranges::sort(edges);
    Require(std::ranges::adjacent_find(edges) == edges.end(), "repeated directed edge");
    for (const auto& [a, b] : edges) {
        Require(std::ranges::binary_search(edges, std::pair{b, a}), "missing opposite");
    }
}

/**
 * @brief Creates the independent plate and wall from the application regression.
 * @return The immutable union.
 */
Body Angle() {
    const auto joined = Boolean(Box({20., 10., 2.}), Box({2., 10., 12.}), BoolOp::UNION);
    return joined && joined->size() == 1 ? joined->front() : Body{};
}

/**
 * @brief Reads the first inward leg direction from the input joint alone.
 * @param stock Source body.
 * @param pick Joint location.
 * @return Unit vector across the first plane.
 */
Point FirstSupport(const Body& stock, Point pick) {
    const auto& shell = stock.Shell();
    const auto  pair  = Detail::SweepOrder::Supports(stock, NearestEdge(stock, pick).value().edge_);
    const auto& use   = shell.uses_[pair.x];
    const auto& plane = shell.faces_[shell.loops_[use.loop_].face_].plane_;
    const auto  run   = shell.vertices_[shell.uses_[pair.y].vertex_] - shell.vertices_[use.vertex_];
    return glm::normalize(glm::cross(glm::cross(plane.du_, plane.dv_), run));
}

/**
 * @brief Constructs the same directed spatial profile via the public extrusion API.
 * @param count Number of vertices in the base wire.
 * @return Independent checked source, without any reference-side data.
 */
Body Sweep(unsigned count) {
    Point  axis;
    double height;
    std::cin >> axis.x >> axis.y >> axis.z >> height;
    std::vector<Point> points(count);
    for (auto& p : points) {
        std::cin >> p.x >> p.y >> p.z;
    }
    std::vector<Curve> profile;
    profile.reserve(count);
    for (unsigned i = 0; i < count; ++i) {
        profile.push_back(Curve::LineChecked(points[i], points[(i + 1) % count]).value());
    }
    auto stock = Extrude(profile, axis, height);
    Require(bool(stock), "source extrusion");
    return stock;
}

/**
 * @brief Runs the operator, checking immutable ownership, full geometry and history.
 * @param stock Original checked solid.
 * @param pick Joint location.
 * @param legs Ordered distances.
 * @param height Signed height from the chord.
 * @return Checked result or a rejected operation.
 */
Body Solve(const Body& stock, Point pick, std::array<double, 2> legs, double height) {
    Require(bool(stock), "invalid stock");
    const auto  before = stock.Volume();
    const auto* shell  = &stock.Shell();
    BodyHistory history(2);
    Require(history.Commit(stock), "commit stock");
    const auto bead = FootBlendBody(stock, pick, legs, height);
    Require(
        stock.Volume() == before && &stock.Shell() == shell && stock.Check(CheckLevel::ALL),
        "source modified");
    if (!bead) {
        Require(
            !history.Commit(bead) && &history.Current().Shell() == shell, "failed edit published");
        return {};
    }
    Require(
        bead.Volume() > 0. && bead.Area() > 0. && bead.Check(CheckLevel::ALL) &&
            bead.Shell().IsClosedManifold(),
        "invalid bead");
    Mesh(bead);
    Require(
        history.Commit(bead) && history.Undo() && &history.Current().Shell() == shell &&
            history.Current().Volume() == before && history.Redo() &&
            &history.Current().Shell() == &bead.Shell(),
        "history mismatch");
    return bead;
}

/**
 * @brief Emits checked topology, mass, vertices and three parameter samples per edge.
 * @param body Independent body or failed handle.
 */
void Report(const Body& body) {
    if (!body) {
        std::cout << " refused\n";
        return;
    }
    const auto counts = body.Counts();
    std::cout << " ok true " << counts.vertices_ << ' ' << counts.edges_ << ' ' << counts.faces_
              << ' ' << body.Area() << ' ' << body.Volume();
    const auto write = [](Point p) { std::cout << ' ' << p.x << ' ' << p.y << ' ' << p.z; };
    for (auto p : body.Shell().vertices_) {
        write(p);
    }
    for (std::size_t e = 0; e < counts.edges_; ++e) {
        for (double t : {.25, .5, .75}) {
            write(body.Shell().EdgePoint(e, t).value());
        }
    }
    std::cout << '\n';
}

/**
 * @brief Processes matched original inputs and checks each operation independently.
 * @param supports Print the first projected support before solving.
 * @return Zero on complete input.
 */
int Compare(bool supports) {
    std::cout << std::setprecision(17);
    unsigned id, n;
    Point    pick;
    double   a, b, h;
    while (std::cin >> id) {
        if (!(std::cin >> n >> pick.x >> pick.y >> pick.z >> a >> b >> h) ||
            (n != 0 && (n < 3 || n > 256))) {
            return 1;
        }
        const auto stock = n == 0 ? Angle() : Sweep(n);
        if (supports) {
            const auto first = FirstSupport(stock, pick);
            std::cout << id << ' ' << first.x << ' ' << first.y << ' ' << first.z << '\n';
            continue;
        }
        if (!std::cin) {
            return 1;
        }
        std::cout << id;
        Report(Solve(stock, pick, {a, b}, h));
    }
    return std::cin.eof() ? 0 : 1;
}

/**
 * @brief Checks a junction beyond the first support word and a second height snapshot.
 */
void TallProfile() {
    constexpr unsigned count = 72;
    constexpr unsigned notch = 65;
    Region             region;
    for (unsigned i = 0; i < count; ++i) {
        const auto theta  = 2. * std::numbers::pi * (double(i) - notch) / count;
        const auto radius = i == notch ? 16. : 20.;
        region.outer_.emplace_back(radius * std::cos(theta), radius * std::sin(theta));
    }
    // Two 3:4:5 legs give equal drops. The outgoing wall's base vertex
    // precedes the other in the diagonal sort because the upper cap is higher.
    region.outer_[notch - 1] = {17.5, -2.};
    region.outer_[notch + 1] = {17.5, 2.};
    std::vector<Curve> lines;
    for (unsigned i = 0; i < count; ++i) {
        lines.push_back(Curve::LineChecked(
                            Point(region.outer_[i], 0.), Point(region.outer_[(i + 1) % count], 0.))
                            .value());
    }
    const auto spatial = Extrude(lines, Point{0., 0., 1.}, 6.);
    const auto sketch  = Extrude(region, 6.);
    Require(spatial && sketch, "long profile");
    const Point pick{region.outer_[notch], 3.};
    const auto  index = NearestEdge(spatial, pick).value().edge_;
    Require(
        index == 2 * count + notch &&
            Detail::SweepOrder::Supports(spatial, index) != spatial.Shell().edges_[index],
        "second support word");
    for (std::size_t i = 0; i < sketch.Shell().edges_.size(); ++i) {
        Require(
            Detail::SweepOrder::Supports(sketch, i) == sketch.Shell().edges_[i],
            "unexpected sketch order");
    }
    const auto first  = FirstSupport(spatial, pick);
    const auto edited = spatial.WithHeight(9.);
    Require(
        edited && glm::distance(first, FirstSupport(edited, pick)) < 1.e-12,
        "support lost on height edit");
    const auto a = Solve(spatial, pick, {.5, .75}, 0.);
    const auto b = Solve(edited, pick, {.5, .75}, 0.);
    Require(
        a && b && std::abs(b.Volume() - 1.5 * a.Volume()) < 1.e-10, "height edit changed section");
}

/**
 * @brief Verifies chord volume, both signed heights, overhangs, refusal and cancellation.
 */
void Smoke() {
    TallProfile();
    const auto  stock = Angle();
    const Point p{2., 5., 2.};
    const auto  flat  = Solve(stock, p, {3., 3.}, 0.);
    const auto  up    = Solve(stock, p, {3., 3.}, .5);
    const auto  down  = Solve(stock, p, {3., 3.}, -.5);
    const auto  major = Solve(stock, p, {3., 3.}, 4.);
    Require(
        flat && std::abs(flat.Volume() - 45.) < 1.e-9 && flat.Counts().faces_ == 5, "flat section");
    Require(
        up && down && major && down.Volume() < flat.Volume() && flat.Volume() < up.Volume() &&
            up.Volume() < major.Volume(),
        "signed arc");
    const auto nan = std::numeric_limits<double>::quiet_NaN();
    Require(
        !Solve(stock, p, {0., 2.}, 0.) && !Solve(stock, p, {2., nan}, 0.) &&
            !Solve(stock, p, {2., 2.}, nan) && !Solve(stock, p, {3., 3.}, -1.),
        "invalid section");
    Require(
        !Solve(stock, {0., 5., 0.}, {2., 2.}, 0.) && !Solve(stock, {200., 5., 2.}, {2., 2.}, 0.),
        "outside pick");
    Stop      stop;
    WorkScope scope(stop);
    stop.Request();
    Require(!FootBlendBody(stock, p, {3., 3.}), "cancelled");
}

}

/**
 * @brief Runs the independent smoke or data stream.
 * @param argc Argument count.
 * @param argv Optional --compare or --supports flag.
 * @return Zero on success.
 */
int main(int argc, char** argv) {
    if (argc == 2 && std::string_view(argv[1]) == "--compare") {
        return Compare(false);
    }
    if (argc == 2 && std::string_view(argv[1]) == "--supports") {
        return Compare(true);
    }
    if (argc != 1) {
        return 1;
    }
    Smoke();
    std::cout << "foot blend smoke passed\n";
}
