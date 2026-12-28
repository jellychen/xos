/**
 * @file skin-test.cc
 * @brief Checks closed vertex links, oriented volumes and collision recovery for skeleton skins.
 */

#include "skin/skin.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <map>
#include <numbers>
#include <string_view>
#include <vector>

#include <glm/geometric.hpp>

namespace {

using namespace XOS::TS;

/**
 * @brief Stops on a failed contract in debug and release builds.
 * @param condition Required test outcome.
 * @param label Diagnostic for the failing geometry.
 */
void Require(bool condition, const char* label) {
    if (!condition) {
        std::fprintf(stderr, "Skin test failed at %s\n", label);
        std::abort();
    }
}

/**
 * @brief Checks directed incidences and vertex links independently of the Soup validator.
 * @param mesh Published mesh to inspect.
 * @param euler Expected Euler characteristic across all connected components.
 * @return Oriented volume of the triangulated polygon fans.
 */
double Inspect(const Soup& mesh, int euler) {
    const auto points  = mesh.Vertices().View();
    const auto corners = mesh.FacesIndices().View();
    const auto counts  = mesh.FacesVerticesCount().View();

    /*
     * Each vertex link maps an incoming neighbor to its unique outgoing neighbor.
     */
    std::vector<std::map<uint32_t, uint32_t>> fans(points.size());
    size_t                                    cursor = 0;
    double                                    volume = 0;
    Require(!points.empty() && !counts.empty(), "nonempty surface");
    for (auto count : counts) {
        Require((count == 3 || count == 4) && cursor + count <= corners.size(), "polygon range");
        const auto loop = corners.subspan(cursor, count);
        cursor += count;
        for (unsigned i = 0; i < count; ++i) {
            const auto a = loop[i], b = loop[(i + 1) % count], c = loop[(i + 2) % count];
            Require(a < points.size() && b < points.size() && c < points.size(), "valid indices");
            Require(fans[b].emplace(a, c).second, "unique directed edge");
            const glm::dvec3 x(points[a]), y(points[b]), z(points[c]);
            const auto       area = glm::cross(y - x, z - x);
            Require(
                glm::length(area) > 0 && std::isfinite(glm::length(area)), "nondegenerate corner");
            if (i + 2 < count) {
                volume += glm::dot(x, area) / 6;
            }
        }
    }
    Require(cursor == corners.size(), "no unused corners");
    for (size_t i = 0; i < fans.size(); ++i) {
        const auto& fan = fans[i];
        Require(fan.size() >= 3, "no isolated or dangling vertex");
        const auto start = fan.begin()->first;
        auto       next  = start;
        for (size_t j = 0; j < fan.size(); ++j) {
            Require(fan.contains(next) && fans[next].contains(uint32_t(i)), "reverse half edge");
            next = fan.at(next);
            Require((next == start) == (j + 1 == fan.size()), "exactly one closed fan");
        }
    }
    Require(
        long(points.size()) - long(cursor / 2) + long(counts.size()) == euler,
        "Euler characteristic");
    Require(volume > 0 && std::isfinite(volume), "outward orientation");
    return volume;
}

/**
 * @brief Creates a three-way joint with a specified angle between the two arms.
 * @param degrees Angle in degrees.
 * @param radius Section half width in model units.
 * @return Independent test skeleton.
 */
Skin::Graph Fork(double degrees, double radius = 0.25) {
    const double angle = degrees * std::numbers::pi / 360;
    Skin::Graph  graph;
    const auto   center = graph.Add({0, 0, 0}, radius);
    graph.Connect(center, graph.Add({0, -4, 0}, radius));
    for (double sign : {-1.0, 1.0}) {
        graph.Connect(
            center, graph.Add({sign * 4 * std::sin(angle), 4 * std::cos(angle), 0}, radius));
    }
    return graph;
}

/**
 * @brief Checks analytic cross sections, shared bend vertices, disjoint pieces and fused crossings.
 */
void CheckShapes() {
    Skin::Graph graph;
    graph.Add({0, 0, 0}, {0.5, 0.25});
    graph.Add({0, 0, 4}, {0.5, 0.25});
    graph.Connect(0, 1);
    Skin::Status status;
    auto         box = Skin::Build(graph, {}, &status);
    Require(box && status == Skin::Status::CAGE && std::abs(Inspect(*box, 2) - 2) < 1e-8, "box");
    Require(box->FacesVerticesCount().Count() == 18, "longitudinal density");
    graph.nodes_[1].radius_ *= 2;
    auto taper = Skin::Build(graph);
    Require(taper && std::abs(Inspect(*taper, 2) - 14.0 / 3) < 1e-5, "taper volume");
    Require(std::abs(Inspect(*box, 2) - 2) < 1e-8, "independent output");

    /*
     * Reversing the endpoint order of individual edges must leave the cycle closed.
     */
    Skin::Graph loop;
    loop.Add({0, 0, 0}, 0.25);
    loop.Add({4, 0, 0}, 0.25);
    loop.Add({4, 4, 0}, 0.25);
    loop.Add({0, 4, 0}, 0.25);
    loop.Connect(0, 1);
    loop.Connect(2, 1);
    loop.Connect(2, 3);
    loop.Connect(0, 3);
    auto ring = Skin::Build(loop, {}, &status);
    Require(ring && status == Skin::Status::CAGE, "closed path");
    Inspect(*ring, 0);

    Skin::Graph cross;
    cross.Add({-2, 0, 0}, 0.25);
    cross.Add({2, 0, 0}, 0.25);
    cross.Add({0, -2, 2}, 0.25);
    cross.Add({0, 2, 2}, 0.25);
    cross.Connect(0, 1);
    cross.Connect(2, 3);
    auto separate = Skin::Build(cross);
    Require(separate != nullptr, "disjoint components");
    Inspect(*separate, 4);
    cross.nodes_[2].position_.z = cross.nodes_[3].position_.z = 0;
    auto fused                                                = Skin::Build(cross, {}, &status);
    Require(fused && status == Skin::Status::REBUILT, "crossing recovery");
    Inspect(*fused, 2);
    Require(
        !Skin::Build(cross, {.max_samples_ = 0}, &status) && status == Skin::Status::UNSAFE,
        "strict cage");
    Require(
        !Skin::Build(cross, {.max_samples_ = 64}, &status) && status == Skin::Status::LIMIT,
        "grid cap");
}

/**
 * @brief Exercises joint stitching and the sharp angles from the reference probe.
 */
void CheckJoints() {
    for (double angle : {120, 90, 60, 45, 30, 20, 10, 5}) {
        Skin::Status status;
        auto         result = Skin::Build(Fork(angle), {}, &status);
        Require(result != nullptr, "fork");
        Inspect(*result, 2);
        const auto sizes = result->FacesVerticesCount().View();
        std::printf(
            "fork %.0f %s quads %zu / %zu\n",
            angle,
            status == Skin::Status::CAGE ? "cage" : "rebuilt",
            size_t(std::count(sizes.begin(), sizes.end(), 4u)),
            sizes.size());
        if (angle >= 20) {
            Require(status == Skin::Status::CAGE, "local hub");
        }
    }
    Skin::Graph star;
    star.Add({0, 0, 0}, 0.2);
    for (unsigned i = 0; i < 3; ++i) {
        for (double sign : {-1.0, 1.0}) {
            glm::dvec3 tip(0);
            tip[i] = sign * 2;
            star.Connect(0, star.Add(tip, 0.2));
        }
    }
    auto mesh = Skin::Build(star, {.max_samples_ = 0});
    Require(mesh != nullptr, "six-way junction");
    Inspect(*mesh, 2);

    /*
     * Planar spokes exercise the convex hull across a wide range of junction valences.
     */
    for (unsigned degree : {7, 12, 16, 24, 32, 36, 48, 64, 96}) {
        const double length = std::max(4.0, degree * 0.09);
        Skin::Graph  spokes;
        spokes.Add({0, 0, 0}, 0.2);
        for (unsigned i = 0; i < degree; ++i) {
            const auto t   = 2 * std::numbers::pi * i / degree;
            const auto tip = spokes.Add({length * std::cos(t), length * std::sin(t), 0}, 0.2);
            spokes.Connect(0, tip);
        }
        Skin::Status status;
        auto         skin = Skin::Build(spokes, {}, &status);
        std::printf(
            "%u spokes %s\n",
            degree,
            skin ? (status == Skin::Status::CAGE ? "cage" : "rebuilt") : "failed");
        Require(skin && status == Skin::Status::CAGE, "spokes");
        Inspect(*skin, 2);
    }
}

/**
 * @brief Builds a lattice of shared square cycles with interior four-way junctions.
 * @param width Number of vertices per side, at least two.
 * @return Connected skeleton with (width minus one) squared independent cycles.
 */
Skin::Graph Lattice(unsigned width) {
    /*
     * Preserve IDs while varying the traversal direction on alternating edges.
     */
    Skin::Graph graph;
    graph.nodes_.reserve(size_t(width) * width);
    graph.edges_.reserve(2 * width * (width - 1));
    for (unsigned y = 0; y < width; ++y) {
        for (unsigned x = 0; x < width; ++x) {
            const auto id = graph.Add({2.0 * x, 2.0 * y, 0.0}, 0.25);
            if (x) {
                graph.Connect(id, id - 1);
            }
            if (y) {
                graph.Connect(id - width, id);
            }
        }
    }
    return graph;
}

/**
 * @brief Tests independent cycles at shared nodes and short branches attached to a ring.
 */
void CheckCycles() {
    /*
     * Upper and lower diamonds touch at a single branch. No endpoint caps are allowed.
     */
    Skin::Graph pair;
    pair.Add({0, 0, 0}, 0.25);
    for (double sign : {1.0, -1.0}) {
        const auto a = pair.Add({2, sign * 2, 0}, 0.25);
        const auto b = pair.Add({0, sign * 4, 0}, 0.25);
        const auto c = pair.Add({-2, sign * 2, 0}, 0.25);
        pair.Connect(0, a);
        pair.Connect(a, b);
        pair.Connect(c, b);
        pair.Connect(c, 0);
    }
    auto result = Skin::Build(pair, {.max_samples_ = 0});
    Require(result != nullptr, "shared four-way node");
    Inspect(*result, -2);
    pair.Connect(0, pair.Add({0, 0, 3}, 0.18));
    pair.Connect(0, pair.Add({0, 0, -3}, 0.18));
    auto branches = Skin::Build(pair, {.max_samples_ = 0});
    Require(branches != nullptr, "six-way node with two cycles");
    Inspect(*branches, -2);

    /*
     * One more cycle changes the surface Euler characteristic by minus two.
     */
    for (unsigned width : {3, 5, 10}) {
        auto graph = Lattice(width);
        auto net   = Skin::Build(graph, {.max_samples_ = 0});
        Require(net != nullptr, "shared square grid");
        Inspect(*net, 2 - 2 * int((width - 1) * (width - 1)));
    }

    /*
     * A cube frame has eight three-way joints and five independent cycles.
     */
    Skin::Graph cube;
    for (unsigned i = 0; i < 8; ++i) {
        cube.Add({2.0 * (i & 1), 2.0 * ((i >> 1) & 1), 2.0 * (i >> 2)}, 0.2);
        for (unsigned bit : {1, 2, 4}) {
            if (i & bit) {
                cube.Connect(i, i ^ bit);
            }
        }
    }
    auto frame = Skin::Build(cube, {.max_samples_ = 0});
    Require(frame != nullptr, "cube skeleton");
    Inspect(*frame, -8);

    /*
     * Both pole collars point inward. Their hulls must extend past the skeleton
     * endpoints while leaving all five handles and all six paths intact.
     */
    Skin::Graph poles;
    poles.Add({0, 0, -2}, 0.15);
    poles.Add({0, 0, 2}, 0.15);
    for (unsigned i = 0; i < 6; ++i) {
        const auto t  = i * std::numbers::pi / 3;
        const auto id = poles.Add({2 * std::cos(t), 2 * std::sin(t), 0}, 0.15);
        poles.Connect(0, id);
        poles.Connect(id, 1);
    }
    auto shell = Skin::Build(poles, {.max_samples_ = 0});
    Require(bool(shell), "inward collars");
    Inspect(*shell, -8);
    const auto points = shell->Vertices().View();
    const auto [bottom, top] =
        std::minmax_element(points.begin(), points.end(), [](auto a, auto b) { return a.z < b.z; });
    Require(bottom->z < -2 && top->z > 2, "pole centers enclosed");

    /*
     * Sweep closed nonplanar paths with periodically varying rectangular sections.
     */
    for (unsigned count = 6; count <= 70; ++count) {
        Skin::Graph curve;
        for (unsigned i = 0; i < count; ++i) {
            const double t = 2 * std::numbers::pi * i / count;
            curve.Add(
                {3 * std::cos(t), 3 * std::sin(t), 0.5 * std::sin(3 * t)},
                {0.16 + 0.03 * std::sin(t), 0.12});
            curve.Connect(i, (i + 1) % count);
        }
        curve.Connect(0, curve.Add({5, 0, 0}, 0.16));
        auto ring = Skin::Build(curve, {.max_samples_ = 0});
        Require(ring != nullptr, "nonplanar closed curve with spur");
        Inspect(*ring, 0);
    }
}

/**
 * @brief Measures complete builds separately from the independent topology audit.
 * @param graph Borrowed benchmark input.
 * @param name Printed test case.
 * @param runs Number of timed calls after warmup.
 */
void Measure(const Skin::Graph& graph, const char* name, unsigned runs) {
    /*
     * Report a median including output allocation and all production validation.
     */
    using Clock = std::chrono::steady_clock;
    auto sample = Skin::Build(graph);
    Require(sample != nullptr, name);
    std::vector<double> times;
    times.reserve(runs);
    for (unsigned i = 0; i < runs; ++i) {
        const auto start = Clock::now();
        auto       mesh  = Skin::Build(graph);
        const auto stop  = Clock::now();
        Require(mesh && mesh->FacesIndices().Count() == sample->FacesIndices().Count(), name);
        times.push_back(std::chrono::duration<double, std::micro>(stop - start).count());
    }
    std::sort(times.begin(), times.end());
    std::printf(
        "%s %zu faces, median %.2f us (%u builds)\n",
        name,
        sample->FacesVerticesCount().Count(),
        times[runs / 2],
        runs);
}

/**
 * @brief Verifies fail-closed behavior and input validation before allocation.
 */
void CheckFailures() {
    Skin::Graph graph;
    Require(!Skin::Build(graph), "empty");
    graph.Add({0, 0, 0}, 1);
    graph.Connect(0, 1);
    Require(!Skin::Build(graph), "index");
    graph.Add({0, 0, 0}, 1);
    Require(!Skin::Build(graph), "zero length");
    graph.nodes_[1].position_.x = 3;
    graph.Connect(1, 0);
    Require(!Skin::Build(graph), "reverse duplicate");
    graph.edges_.pop_back();
    Require(!Skin::Build(graph, {.max_faces_ = 5}), "face limit");
    Require(!Skin::Build(graph, {.max_bands_ = 0}), "band limit");
    for (double value :
         {0.0,
          -1.0,
          std::numeric_limits<double>::quiet_NaN(),
          std::numeric_limits<double>::infinity()}) {
        graph.nodes_[0].radius_.x = value;
        Require(!Skin::Build(graph), "bad width");
    }
    graph.nodes_[0].radius_.x   = 1;
    graph.nodes_[0].position_.x = 1e10;
    graph.nodes_[1].position_.x = 1e10 + 1;
    Require(!Skin::Build(graph), "float precision collapse");
    graph.nodes_[0].position_.x = 0;
    graph.nodes_[1].position_.x = 3;
    graph.Add({0, 2, 0}, 1);
    Require(!Skin::Build(graph), "isolated node");

    /*
     * A sampled block cannot replace a thick closed curve whose only hole disappeared.
     */
    auto thick = Lattice(2);
    for (auto& node : thick.nodes_) {
        node.radius_ = glm::dvec2(3);
    }
    Require(!Skin::Build(thick), "lost handle");
}

}

/**
 * @brief Runs reference regressions and a deterministic family of distinct junctions.
 * @param argc Number of command line arguments.
 * @param argv Optional --perf for timings or --stress for the larger family.
 * @return Zero after all contract checks pass.
 */
int main(int argc, char** argv) {
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    CheckCycles();
    CheckShapes();
    CheckJoints();
    CheckFailures();
    if (argc == 2 && std::string_view(argv[1]) == "--perf") {
        Measure(Fork(60), "fork", 201);
        Measure(Fork(5), "fusion", 21);
        Measure(Lattice(16), "grid", 11);
    }

    /*
     * Extend the regression family without changing the ordinary build's test duration.
     */
    const unsigned trials = argc == 2 && std::string_view(argv[1]) == "--stress" ? 100000 : 1000;
    size_t         cages  = 0;
    for (unsigned i = 0; i < trials; ++i) {
        auto graph                  = Fork(15 + (i % 160), 0.12 + 0.001 * (i % 121));
        graph.nodes_[2].position_.z = std::sin(double(i)) * 0.25;
        Skin::Status status;
        auto         result = Skin::Build(graph, {}, &status);
        Require(result != nullptr, "varied joints");
        cages += status == Skin::Status::CAGE;
        Inspect(*result, 2);
    }
    std::printf("Verified %u junctions, %zu direct\n", trials, cages);
    return 0;
}
