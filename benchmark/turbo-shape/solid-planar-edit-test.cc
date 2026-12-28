/**
 * @file solid-planar-edit-test.cc
 * @brief Exercises planar edit ownership, trims, sheet boundaries and conversion to solid walls.
 */

#include <solid/solid.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <iostream>
#include <limits>
#include <numbers>
#include <random>
#include <source_location>
#include <stdexcept>

namespace {
using namespace XOS::TS::Solid;
using Point    = glm::dvec3;
using Kernel   = HeldKernel;
using Segments = std::vector<PlacedSegment>;

/**
 * @brief Checks invariants even when assertions are disabled.
 * @param ok Expected result.
 * @param site Source location.
 */
void Require(bool ok, std::source_location site = std::source_location::current()) {
    if (!ok) {
        throw std::runtime_error("planar edit failure at " + std::to_string(site.line()));
    }
}

/**
 * @brief Adds a rectangular ring in either direction.
 * @param edges Accumulated source curves.
 * @param a First corner.
 * @param b Opposite corner.
 * @param reverse Reverse traversal.
 */
void Rectangle(Segments& edges, Point a, Point b, bool reverse = false) {
    std::array corners{
        a, Point{b.x, a.y, a.z},
         b, Point{a.x, b.y, a.z}
    };
    if (reverse) {
        std::ranges::reverse(corners);
    }
    for (unsigned i = 0; i < 4; ++i) {
        edges.emplace_back(SpatialLine{corners[i], corners[(i + 1) % 4]});
    }
}

/**
 * @brief Validates independent area, endpoint identity and every oriented trim.
 * @param sheet A candidate whose first face is the reference region.
 * @param area Expected material area of its first face.
 * @param loops Expected number of trim rings.
 * @param render Exercise the display mesh path.
 */
void Verify(
    const std::optional<PlanarSheet>& sheet,
    double                            area,
    std::size_t                       loops,
    bool                              render = false) {
    Require(bool(sheet));
    const auto& top = sheet->Incidence();
    Require(top.CheckStructure() && top.FaceLoops(0)->size() == loops);
    Require(top.IsSheet() == (top.Faces().Ids().size() == 1));
    Require(top.OpenFaceShells().size() == top.Faces().Ids().size());
    const auto props = sheet->Properties(0);
    Require(props && std::abs(props->first - area) < 1.e-9 * std::max(1., area));
    const auto& chart = sheet->Chart();
    const auto& frame = chart.frame_;
    for (std::size_t i = 0; i < top.Faces().Ids().size(); ++i) {
        std::size_t index = 0;
        const auto  rings = *top.FaceLoops(i);
        const auto  trims = sheet->Trims(i);
        for (const auto& ring : rings) {
            const auto& rim = std::get<0>(ring);
            auto previous   = top.EdgeVertices(rim.back().first).value()[rim.back().second ? 1 : 0];
            for (const auto& [edge, forward] : rim) {
                const auto endpoints = top.EdgeVertices(edge).value();
                Require(endpoints[forward ? 0 : 1] == previous);
                previous          = endpoints[forward ? 1 : 0];
                const auto& curve = sheet->Edges()[top.Edges().Ids()[edge]];
                const auto& trim  = trims[index++];
                const auto  r = curve.Space().Range(), s = trim.Space().Range();
                for (double t : {0., .5, 1.}) {
                    const auto p  = curve.Point(r.x + (forward ? t : 1. - t) * (r.y - r.x)).value();
                    const auto uv = trim.Point(s.x + t * (s.y - s.x)).value() * chart.scale_;
                    Require(
                        glm::distance(p, frame.origin_ + frame.du_ * uv.x + frame.dv_ * uv.y) <
                        1.e-8);
                    if (t == 1.) {
                        Require(glm::distance(p, sheet->VertexPoint(previous).value()) < 1.e-8);
                    }
                }
            }
        }
        Require(index == trims.size());
    }
    Require(!sheet->VertexPoint(top.Vertices().Ids().size()));
    if (render) {
        Require(bool(sheet->Triangulate(.002)));
    }
}

/**
 * @brief Compares single and repeated polygon picks around two differently sized holes.
 */
void HolePicks() {
    Segments curves;
    Rectangle(curves, {0, 0, 0}, {12, 12, 0});
    Rectangle(curves, {2, 2, 0}, {4, 4, 0}, true);
    Rectangle(curves, {6, 6, 0}, {9, 10, 0}, true);
    std::ranges::reverse(curves);
    const auto sheet = Kernel::PlanarFaces(curves);
    Verify(sheet, 128., 3);
    PlanarHistory history;
    const auto    pick = [&](std::span<const Point> points) {
        return Kernel::Untrim(*sheet, 0, points, false, true, &history);
    };
    for (const auto p : {
             Point{   3, 3,   0},
             Point{   4, 4,   0},
             Point{4.25, 3, .25},
             Point{   7, 8,   0}
    }) {
        const std::array at{p, p};
        const auto       single   = pick(std::span(at).first(1));
        const double     expected = p.x > 6. ? 140. : 132.;
        Verify(single, expected, 2);
        const auto ids = history.edges_;
        Verify(pick(at), expected, 2);
        Require(history.edges_ == ids);
    }
    const std::array both{
        Point{3, 3, 0},
        Point{7, 8, 0}
    };
    Verify(pick(both), 144., 1);
    const auto before = history;
    for (const auto p : {
             Point{4.9, 3,                                        0},
             Point{  3, 3,                                      .86},
             Point{  3, 3, std::numeric_limits<double>::quiet_NaN()}
    }) {
        const std::array bad{p, both.front()};
        Require(!pick(std::span(bad).first(1)) && !pick(bad));
        Require(history.edges_ == before.edges_ && history.faces_ == before.faces_);
    }
    Verify(sheet, 128., 3);
}

/**
 * @brief Checks adjacency, symmetric walls, detached islands and history isolation.
 */
void Islands() {
    Segments curves;
    Rectangle(curves, {0, 0, 0}, {20, 20, 0});
    Rectangle(curves, {2, 2, 0}, {12, 12, 0}, true);
    Rectangle(curves, {4, 4, 0}, {10, 10, 0});
    Rectangle(curves, {5, 5, 0}, {9, 9, 0}, true);
    Rectangle(curves, {15, 2, 0}, {18, 6, 0}, true);
    const auto original = Kernel::PlanarFaces(curves);
    Verify(original, 288., 3, true);
    Require(original->Incidence().Faces().Ids().size() == 2);
    const auto       poles = original->Support().controls_;
    PlanarHistory    history;
    const std::array picks{
        Point{16, 3, 0},
        Point{16, 3, 0}
    };
    const auto one =
        Kernel::Untrim(*original, 0, std::span<const Point>(picks), false, true, &history);
    Verify(one, 300., 2, true);
    Require(
        one->Support().controls_ == poles && history.faces_.size() == 2 &&
        history.edges_.size() == 16);
    const auto before = history;
    Require(!Kernel::Untrim(*original, 0, {}, false, true, &history));
    const std::array bad{
        Point{16,  3, 0},
        Point{40, 50, 0}
    };
    Require(!Kernel::Untrim(*original, 0, std::span<const Point>(bad), false, false, &history));
    Require(!Kernel::Untrim(*original, 9, {}, true, false, &history));
    Require(!Kernel::Untrim(*original, 0, std::span<const Point>{}, false, false, &history));
    Require(history.edges_ == before.edges_ && history.faces_ == before.faces_);
    const auto all = Kernel::Untrim(*original, 0, {}, false, false, &history);
    Verify(all, 400., 1, true);
    Require(all->Support().controls_ == poles && history.faces_ == std::vector<std::uint32_t>{0});
    const auto restored = Kernel::Untrim(*original, 0, {}, true, false, &history);
    const auto scale    = original->Chart().scale_;
    Verify(restored, scale.x * scale.y, 1, true);
    Require(history.edges_.size() == 4 && std::ranges::all_of(history.edges_, [](auto i) {
                return i == PlanarHistory::generated_;
            }));
    const std::array<std::size_t, 3> ids{1, 0, 0};
    const auto moved = Kernel::OffsetSurface(*original, ids, 3., .01, &history);
    Verify(moved, 288., 3, true);
    Require(history.faces_ == std::vector<std::uint32_t>({0, 1}) && history.edges_.size() == 20);
    const auto redo =
        Kernel::Untrim(*original, 0, std::span<const Point>(picks), false, true, &history);
    Require(
        redo && redo->Support().controls_ == one->Support().controls_ &&
        history.edges_ == before.edges_);
    Require(original->Support().controls_ == poles && original->Edges().size() == 20);
    Require(!Kernel::Thicken(*original, .5));
    Require(!Kernel::OffsetSurface(*original, {}, 1.));
    Require(!Kernel::OffsetSurface(*original, ids, 1., 0.));
    Require(!Kernel::OffsetSurface(*original, ids, 1.e6));
    Require(!Kernel::OffsetSurface(*original, std::array<std::size_t, 1>{2}, 1.));
    Require(!Kernel::ExtendEdges(*original, picks, .5));
    const auto ring = Kernel::OffsetSurface(*original, std::array<std::size_t, 1>{1}, .3);
    Verify(ring, 20., 2, true);
    for (const auto d : {-.5, .5}) {
        auto wall = Kernel::Thicken(*ring, d, true);
        Require(wall && wall->Native().Check() && wall->Native().Shell().IsClosedManifold());
        Require(std::abs(wall->Native().Volume() - 10.) < 1.e-8);
    }
}

/**
 * @brief Checks retained solid ids, annular rational trims and real-world face orientations.
 */
void Supports() {
    Region section;
    section.outer_ = {
        {0, 0},
        {8, 0},
        {8, 4},
        {4, 4},
        {4, 8},
        {0, 8}
    };
    section.holes_ = {
        {{1, 1}, {1, 3}, {3, 3}, {3, 1}}
    };
    const auto body = Kernel::Hold(Extrude(section, 3.));
    Require(bool(body));
    const auto face = Kernel::CopyFaces(
        *body,
        std::array{
            Point{2, 6, 3}
    });
    Require(bool(face));
    PlanarHistory history;
    const auto    lid = Kernel::Untrim(*face, 0, {}, false, &history);
    Verify(lid, 48., 1, true);
    Require(history.faces_.front() == 0 && history.edges_.size() == 6);
    const auto reverse = Kernel::ReverseFaces(*face);
    Require(bool(reverse));
    const auto shifted = Kernel::OffsetSurface(*reverse, std::array<std::size_t, 1>{0}, .5);
    Verify(shifted, 44., 2, true);
    Require(std::abs(shifted->Properties(0)->second.z - 2.5) < 1.e-10);
    const auto native = face->Incidence().Faces().Ids()[0];
    const auto top    = Kernel::Untrim(*body, native, {}, true, &history);
    Verify(top, 64., 1, true);
    Require(history.faces_.front() == native);
    Require(body->Native().Check() && std::abs(body->Native().Volume() - 132.) < 1.e-9);
    const auto circle = [](double r) {
        return SpatialArc{
            {0., 0., 0.},
            {0., 0., 1.},
            {1., 0., 0.},
            r, 0., 2. * std::numbers::pi
        };
    };
    const auto annulus = Kernel::PlanarFaces(std::array<PlacedSegment, 2>{circle(6.), circle(2.)});
    Verify(annulus, 32. * std::numbers::pi, 2, true);
    const std::array center{Point{}};
    const auto       disk = Kernel::Untrim(*annulus, 0, std::span<const Point>(center));
    Verify(disk, 36. * std::numbers::pi, 1, true);
    const auto elevated = Kernel::OffsetSurface(*disk, std::array<std::size_t, 1>{0}, -2.);
    Verify(elevated, 36. * std::numbers::pi, 1, true);
    Require(!Kernel::ExtendEdges(*disk, center, .1));
}

/**
 * @brief Exercises sharp, concave, degenerate and unresolved boundary edits.
 */
void Extensions() {
    Segments edges;
    Rectangle(edges, {0, 0, 0}, {6, 4, 0});
    const auto base = Kernel::PlanarFaces(edges);
    Verify(base, 24., 1);
    const std::array picks{
        Point{6, 2, 0},
        Point{3, 4, 0},
        Point{6, 2, 0}
    };
    PlanarHistory h;
    const auto    grown = Kernel::ExtendEdges(*base, picks, 2., &h);
    Verify(grown, 48., 1, true);
    Require(
        h.edges_.size() == 4 && h.faces_.size() == 1 &&
        base->Support().controls_ == grown->Support().controls_);
    const auto original = h.edges_;
    for (double bad : {0., -1., std::numeric_limits<double>::quiet_NaN()}) {
        Require(!Kernel::ExtendEdges(*base, picks, bad, &h));
    }
    Require(!Kernel::ExtendEdges(
        *base,
        std::array{
            Point{3, 2, 0}
    },
        1.,
        &h));
    Require(!Kernel::ExtendEdges(*base, {}, 1., &h));
    Require(h.edges_ == original);
    Segments                   notch;
    const std::array<Point, 8> rim{
        {{0, 0, 0}, {8, 0, 0}, {8, 8, 0}, {5, 8, 0}, {5, 3, 0}, {3, 3, 0}, {3, 8, 0}, {0, 8, 0}}
    };
    for (std::size_t i = 0; i < rim.size(); ++i) {
        notch.emplace_back(SpatialLine{rim[i], rim[(i + 1) % rim.size()]});
    }
    const auto fork = Kernel::PlanarFaces(notch);
    Verify(fork, 54., 1, true);
    const std::array selected{
        Point{3, 5, 0},
        Point{5, 5, 0}
    };
    Verify(Kernel::ExtendEdges(*fork, selected, .5), 59., 1, true);
    Require(!Kernel::ExtendEdges(*fork, selected, 1.));
    Require(!Kernel::ExtendEdges(*fork, selected, 1.2));
    Require(!Kernel::PlanarFaces({}));
    edges.pop_back();
    Require(!Kernel::PlanarFaces(edges));
}

/**
 * @brief Compares randomized complete products with independent analytical areas.
 * @param count Number of parameter sets.
 */
void Stress(std::size_t count) {
    std::mt19937_64                        random(681331);
    std::uniform_real_distribution<double> length(5., 50.);
    const std::array<std::size_t, 1>       id{0};
    for (std::size_t i = 0; i < count; ++i) {
        const double w = length(random), h = length(random), z = length(random),
                     d = .01 * length(random);
        Segments edges;
        Rectangle(edges, {0, 0, z}, {w, h, z});
        if (i % 3 != 0) {
            Rectangle(edges, {.25 * w, .25 * h, z}, {.75 * w, .75 * h, z}, true);
        }
        const auto b = Kernel::PlanarFaces(edges);
        Require(bool(b));
        if (i % 3 == 0) {
            const std::array at{
                Point{     w, .5 * h, z},
                Point{.5 * w,      0, z}
            };
            Verify(Kernel::ExtendEdges(*b, at, d), (w + d) * (h + d), 1);
        } else if (i % 3 == 1) {
            const std::array at{
                Point{.5 * w, .5 * h, z}
            };
            Verify(Kernel::Untrim(*b, 0, std::span<const Point>(at)), w * h, 1);
        } else {
            const auto moved = Kernel::OffsetSurface(*b, id, -d);
            Verify(moved, .75 * w * h, 2);
            Require(std::abs(moved->Properties(0)->second.z - (z - d)) < 1.e-8);
        }
    }
}
}

/**
 * @brief Runs the planar edit regression suite.
 * @param argc Program and optional stress count.
 * @param argv Argument vector.
 * @return Zero on success.
 */
int main(int argc, char** argv) {
    HolePicks();
    Islands();
    Supports();
    Extensions();
    const auto count = argc > 1 ? std::stoull(argv[1]) : 1024;
    Stress(count);
    std::cout << "Planar trims, ancestry, walls and " << count << " random edits passed\n";
}
