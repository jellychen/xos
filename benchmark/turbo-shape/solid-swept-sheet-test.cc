/**
 * @file solid-swept-sheet-test.cc
 * @brief Checks exact wall geometry, independent trim incidence, free rims and welded rendering.
 */

#include <solid/solid.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <iostream>
#include <limits>
#include <map>
#include <numbers>
#include <random>
#include <source_location>
#include <stdexcept>
#include <glm/geometric.hpp>

namespace {
using namespace XOS::TS::Solid;
using Point  = glm::dvec3;
using UV     = glm::dvec2;
using Index  = std::uint32_t;
using Kernel = HeldKernel;

/**
 * @brief Requires a condition in all build modes.
 * @param ok Expected condition.
 * @param line Failing call site.
 * @throws std::runtime_error If the expected invariant is false.
 */
void Check(bool ok, std::source_location line = std::source_location::current()) {
    if (!ok) {
        throw std::runtime_error("swept sheet check at " + std::to_string(line.line()));
    }
}

/**
 * @brief Checks mesh triangle winding and counts boundary components after welding.
 * @param sheet Verified surface geometry.
 * @param rims Expected number of free cycles.
 * @param tolerance Chord error budget.
 * @return Sum of packed triangle areas.
 */
double InspectMesh(const SweptSheet& sheet, unsigned rims, double tolerance) {
    const auto mesh = sheet.Triangulate(tolerance);
    Check(mesh && mesh.deviation_ <= tolerance && !mesh.triangles_.empty());
    Check(
        mesh.positions_.size() == mesh.weld_.size() && mesh.positions_.size() == mesh.uvs_.size() &&
        mesh.positions_.size() == mesh.normals_.size());
    Check(mesh.triangles_.size() == mesh.triangle_faces_.size());
    std::map<std::pair<Index, Index>, unsigned> edges;
    double                                      area = 0.;
    for (std::size_t i = 0; i < mesh.triangles_.size(); ++i) {
        const auto tri  = mesh.triangles_[i];
        const auto face = mesh.triangle_faces_[i];
        Check(face < sheet.Faces().size());
        const auto& support = sheet.Faces()[face];
        const auto& basis   = support.ControlNet()->basis_;
        const auto  u = basis[0].Range(), v = basis[1].Range();
        for (unsigned j = 0; j < 3; ++j) {
            const auto k = tri[j];
            Check(k < mesh.positions_.size() && mesh.weld_[k] <= k);
            Check(mesh.positions_[k] == mesh.positions_[mesh.weld_[k]]);
            const auto uv = mesh.uvs_[k];
            const auto p  = support.Point(u.x + uv.x * (u.y - u.x), v.x + uv.y * (v.y - v.x));
            Check(p && glm::distance(*p, Point(mesh.positions_[k]) + mesh.origin_) <= tolerance);
            Check(std::abs(glm::length(mesh.normals_[k]) - 1.) < 1.e-5);
            const auto a = mesh.weld_[k], b = mesh.weld_[tri[(j + 1) % 3]];
            Check(a != b && ++edges[{a, b}] == 1);
        }
        const auto a = Point(mesh.positions_[tri.x]);
        const auto n =
            glm::cross(Point(mesh.positions_[tri.y]) - a, Point(mesh.positions_[tri.z]) - a);
        Check(glm::dot(n, Point(mesh.normals_[tri.x])) > 0.);
        area += .5 * glm::length(n);
    }
    std::map<Index, Index> boundary;
    for (auto [edge, count] : edges) {
        const auto [a, b] = edge;
        if (!edges.contains({b, a})) {
            Check(boundary.emplace(a, b).second);
        }
    }
    unsigned cycles = 0;
    while (!boundary.empty()) {
        const auto first   = boundary.begin()->first;
        auto       current = first;
        unsigned   steps   = 0;
        do {
            const auto p = boundary.find(current);
            Check(p != boundary.end());
            current = p->second;
            boundary.erase(p);
            ++steps;
        } while (current != first);
        Check(steps >= 3);
        ++cycles;
    }
    Check(cycles == rims);
    return area;
}

/**
 * @brief Validates every directed edge and the endpoints stored by the topological record.
 * @param sheet Uncapped wall strips.
 * @param faces Expected wall count.
 * @param open Number of chains with free ends.
 * @param components Number of separated strips.
 */
void Inspect(const SweptSheet& sheet, unsigned faces, unsigned open, unsigned components) {
    const auto& top      = sheet.Incidence();
    const auto  edges    = 3 * faces + open;
    const auto  vertices = 2 * (faces + open);
    Check(top.CheckStructure() && top.OpenFaceShells().size() == components);
    Check(top.IsSheet() == (components == 1) && sheet.Faces().size() == faces);
    Check(top.Edges().Ids().size() == edges && top.Vertices().Ids().size() == vertices);
    Check(sheet.Sources().size() == faces && top.LoopPlaces() == faces * 4);
    Check(!sheet.VertexPoint(vertices) && !sheet.EdgeCurve(edges));
    unsigned free = 0;
    for (Index e = 0; e < edges; ++e) {
        const auto pair  = *top.EdgeVertices(e);
        const auto curve = sheet.EdgeCurve(e);
        Check(pair[0] != pair[1] && bool(curve));
        const auto range = curve->Space().Range();
        for (unsigned side = 0; side < 2; ++side) {
            const auto p = sheet.VertexPoint(pair[side]);
            Check(p && glm::distance(*p, curve->Point(range[side]).value()) < 1.e-8);
        }
        const auto uses = *top.EdgeUses(e);
        Check(uses.size() == 1 || (uses.size() == 2 && uses[0].x != uses[1].x));
        free += uses.size() == 1;
        int orientation = 0;
        for (const auto use : uses) {
            const auto loops = *top.FaceLoops(use.x);
            Check(loops.size() == 1 && use.y == 0);
            const auto& rim = std::get<0>(loops.front());
            Check(rim.size() == 4 && rim[use.z].first == e);
            orientation += rim[use.z].second ? 1 : -1;
        }
        Check(uses.size() == 1 || !orientation);
    }
    Check(free == 2 * faces + 2 * open);
}

/**
 * @brief Checks an outer band, a separate open wall, closed rational arcs and borrowed controls.
 */
void Shapes() {
    const SketchChain square{
        PlanarLine{UV(0, 0), UV(4, 0)},
        PlanarLine{UV(4, 0), UV(4, 3)},
        PlanarLine{UV(4, 3), UV(0, 3)},
        PlanarLine{UV(0, 3), UV(0, 0)}
    };
    const SketchChain line{
        PlanarLine{UV(1, 1), UV(3, 1)}
    };
    const auto sheet = Kernel::ExtrudeSheet({}, std::array{square, line}, 5., -1.);
    Check(bool(sheet));
    Inspect(*sheet, 5, 1, 2);
    Check(sheet->Sources().back() == glm::uvec2(1, 0));
    Check(std::abs(InspectMesh(*sheet, 3, 1.e-5) - 96.) < 1.e-6);
    const auto disk = Kernel::ExtrudeSheet(
        {},
        std::array{SketchChain{CircularArc{UV(1, 2), 3., .125, 2. * std::numbers::pi}}},
        0.,
        4.);
    Check(bool(disk));
    Inspect(*disk, 2, 0, 1);
    Check(disk->Sources()[0] == disk->Sources()[1]);
    const auto area = InspectMesh(*disk, 2, .002);
    Check(std::abs(area - 24. * std::numbers::pi) < .05);
    Check(!disk->Triangulate(0.) && !disk->Triangulate(std::numeric_limits<double>::infinity()));
    std::array       controls{UV(0, 0), UV(1, 2), UV(2, -1), UV(3, 1), UV(4, 0)};
    const std::array chain{SketchChain{std::span<const UV>(controls)}};
    const auto       owned = Kernel::ExtrudeSheet({}, chain, 0., 1.);
    Check(bool(owned));
    controls.fill(UV(0.));
    Inspect(*owned, 1, 1, 1);
    Check(InspectMesh(*owned, 1, .001) > 4.);
    Check(!Kernel::ExtrudeSheet({}, chain, 0., 1.));
    Check(owned->Faces().front().Point(1., 1.).value() == Point(4, 0, 1));
}

/**
 * @brief Rejects geometry that would collapse an edge or produce contact between strips.
 */
void Refusals() {
    const SketchChain line{
        PlanarLine{UV(0, 0), UV(4, 0)}
    };
    const auto bad = [&](const SketchChain& chain) {
        Check(!Kernel::ExtrudeSheet({}, std::array{chain}, 0., 1.));
    };
    bad({});
    bad({
        PlanarLine{UV(0, 0), UV(0, 0)}
    });
    bad({
        line[0], PlanarLine{UV(4, 0), UV(1, 0)}
    });
    bad({
        line[0], PlanarLine{UV(4, 1), UV(5, 0)}
    });
    bad({
        line[0], PlanarLine{UV(4, 0), UV(3,  2)},
         PlanarLine{UV(3, 2), UV(1, -2)}
    });
    bad({
        ConicSegment{UV(0, 0), UV(2, 2), UV(4, 0), -1.}
    });
    bad({
        PlanarLine{UV(0, 0), UV(std::numeric_limits<double>::quiet_NaN(), 2)}
    });
    for (const auto stop : {0., 1.e-7, 1.e7, std::numeric_limits<double>::infinity()}) {
        Check(!Kernel::ExtrudeSheet({}, std::array{line}, 0., stop));
    }
    for (const auto point : {UV(0, 0), UV(1, 0), UV(4, 0), UV(1, -1)}) {
        const SketchChain crossing{
            PlanarLine{point, UV(1, 2)}
        };
        Check(!Kernel::ExtrudeSheet({}, std::array{line, crossing}, 0., 2.));
    }
    PlaneForm invalid;
    invalid.dv_ = invalid.du_;
    Check(!Kernel::ExtrudeSheet(invalid, std::array{line}, 0., 2.));
    Check(!Kernel::ExtrudeSheet({}, {}, 0., 2.));
}

/**
 * @brief Checks monotone open chains against independent chord lengths and signed heights.
 * @param count Number of randomly placed strips.
 */
void Stress(std::size_t count) {
    std::mt19937_64 rng(137519);
    const auto      length = [&]() { return double(8 + rng() % 120) / 8.; };
    for (std::size_t n = 0; n < count; ++n) {
        const auto      angle = length();
        const Point     u{std::cos(angle), std::sin(angle), 0.}, v{0., 0., 1.};
        const PlaneForm frame{
            {length(), length(), length()},
            u, v
        };
        const auto     normal = glm::cross(u, v);
        const auto     low = -length(), high = length();
        const unsigned size = 1 + rng() % 8;
        SketchChain    chain;
        UV             a{};
        double         perimeter = 0.;
        for (unsigned i = 0; i < size; ++i) {
            const UV b = a + UV(length(), (i % 2 ? -1. : 1.) * length());
            chain.emplace_back(PlanarLine{a, b});
            perimeter += glm::distance(a, b);
            a = b;
        }
        const auto sheet = Kernel::ExtrudeSheet(frame, std::span(&chain, 1), high, low);
        Check(bool(sheet));
        Inspect(*sheet, size, 1, 1);
        for (Index i = 0; i < size; ++i) {
            Check(sheet->Sources()[i] == glm::uvec2(0, i));
            const auto row    = std::get<PlanarLine>(chain[i]);
            const auto middle = .5 * (row[0] + row[1]);
            const auto expected =
                frame.origin_ + u * middle.x + v * middle.y + .5 * (low + high) * normal;
            Check(glm::distance(sheet->Faces()[i].Point(.5, .5).value(), expected) < 1.e-9);
        }
        Check(std::abs(InspectMesh(*sheet, 1, .0001) - perimeter * (high - low)) < .004);
    }
}
}

/**
 * @brief Exercises wall construction and rejection of invalid profiles.
 * @param argc Argument count.
 * @param argv Program name and optional stress count.
 * @return Zero on success.
 */
int main(int argc, char** argv) {
    Shapes();
    Refusals();
    const auto count = argc > 1 ? std::stoull(argv[1]) : 1024;
    Stress(count);
    std::cout << "Swept sheets, welded rims and " << count << " profiles passed\n";
}
