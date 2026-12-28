/**
 * @file solid-partition-test.cc
 * @brief Checks split natural sides, interval-local trim maps and welded display meshes.
 */
#include <solid/solid.h>
#include <solid/topo/skin-separation.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <fstream>
#include <iostream>
#include <numbers>
#include <stdexcept>
#include <vector>
#include <glm/geometric.hpp>

namespace {
using namespace XOS::TS::Solid;
using P = glm::dvec3;
using R = std::vector<unsigned>;

/**
 * @brief Builds a planar support in the stated orientation.
 * @param o Origin.
 * @param a First direction.
 * @param b Second direction.
 * @return Plane through the origin.
 */
Surface Flat(P o, P a, P b) {
    return Surface::Plane({o, a, b});
}

/**
 * @brief Exercises general native parameter intervals.
 * @param o Lower corner.
 * @param a First edge.
 * @param b Second edge.
 * @return Bilinear tensor support.
 */
Surface Patch(P o, P a, P b) {
    const auto t = Basis::Adopt(1, {-4., -4., 7., 7.}).value();
    const auto u = Basis::Adopt(1, {3., 3., 9., 9.}).value();
    return Surface::Nurbs(
        t,
        u,
        std::array{
            glm::dvec4(o, 1),
            glm::dvec4(o + a, 1),
            glm::dvec4(o + b, 1),
            glm::dvec4(o + a + b, 1)});
}

/**
 * @brief Splits a rational quarter arc between a cap and a ruled wall.
 * @param reverse Reverse the support while retaining its physical orientation.
 * @param rotate Offset the first use, including starts inside the split side.
 * @param cuts Strictly increasing interior parameters of the upper arc.
 * @param bilinear Use tensor supports for both straight radial faces.
 * @return Curved sector with alternating spatial curve directions.
 */
Body Sector(bool reverse, unsigned rotate, std::vector<double> cuts, bool bilinear) {
    P              x{2, 0, 0}, y{0, 2, 0}, z{0, 0, 4}, o(0);
    std::vector<P> pts{o, x, y, z, x + z, y + z};
    auto           profile = Curve::Line(x, x + z);
    auto           wall    = Surface::RevolveNurbs(*profile, o, z, 90, false);
    auto low = wall.IsoCurveChecked(1, 0.).value(), high = wall.IsoCurveChecked(1, 1.).value();
    R    a{3, 4};
    std::vector<CurveEdge> curves{
        {{1, 2}, low}
    };
    unsigned before = 4;
    double   start  = 0;
    for (unsigned i = 0; i <= cuts.size(); ++i) {
        unsigned after = i == cuts.size() ? 5 : unsigned(pts.size());
        double   last  = i == cuts.size() ? 1. : cuts[i];
        if (i < cuts.size()) {
            pts.push_back(high.Point(last).value());
        }
        a.push_back(after);
        auto e = high.Segment(start, last).value();
        if (i % 2) {
            curves.push_back({
                {after, before},
                e.Reversed()
            });
        } else {
            curves.push_back({
                {before, after},
                std::move(e)
            });
        }
        before = after;
        start  = last;
    }
    R ring{1, 2};
    for (auto i = a.size() - 1; i > 0; --i) {
        ring.push_back(a[i]);
    }
    std::rotate(ring.begin(), ring.begin() + rotate % ring.size(), ring.end());
    if (reverse) {
        wall = wall.Reversed(0);
    }
    std::vector<TrimmedFace> f{
        {Flat(o, y, x), false, {0, 2, 1}, {}},
        {Flat(z, x, y), false, a, {}},
        {bilinear ? Patch(o, x, z) : Flat(o, x, z), false, {0, 1, 4, 3}, {}},
        {bilinear ? Patch(o, z, y) : Flat(o, z, y), false, {0, 3, 5, 2}, {}},
        {wall, reverse, ring, {}}
    };
    return Body::FromPatches(pts, f, curves);
}

/**
 * @brief Builds a split upper front side shared with either one or two adjacent surfaces.
 * @param fraction Interior split location.
 * @param neighbor Whether to split the front face as well.
 * @param flip Reverse the roof chart.
 * @param defect Deliberate displacement away from the supporting edge.
 * @return A solid or an empty candidate on invalid incidence.
 */
Body Stock(double fraction, bool neighbor, bool flip, double defect = 0.) {
    const P        x{16, 0, 0}, y{0, 8, 0}, z{0, 0, 4}, o(0), a = x * fraction;
    std::vector<P> pts{o, x, x + y, y, z, z + x, z + x + y, z + y, a + z + P(0, defect, 0)};
    auto           roof = Patch(z, x, y);
    std::vector<TrimmedFace> f{
        {Flat(o, y, x), false, neighbor ? R{0, 3, 2, 1, 9} : R{0, 3, 2, 1}, {}},
        {Patch(x, y, z), false, {1, 2, 6, 5}, {}},
        {Patch(x + y, -x, z), false, {2, 3, 7, 6}, {}},
        {Patch(y, -y, z), false, {3, 0, 4, 7}, {}},
        {flip ? roof.Reversed(0) : roof, flip, {8, 5, 6, 7, 4}, {}}
    };
    if (neighbor) {
        pts.push_back(a);
        f.push_back({
            Patch(o, a, z), false, {0, 9, 8, 4},
                {}
        });
        f.push_back({
            Patch(a, x - a, z), false, {9, 1, 5, 8},
                  {}
        });
    } else {
        f.push_back({
            Patch(o, x, z), false, {0, 1, 5, 8, 4},
                {}
        });
    }
    return Body::FromPatches(pts, f);
}

/**
 * @brief Checks invariants even when assertions are disabled.
 * @param ok Expected condition.
 * @param why Failure label.
 */
void Require(bool ok, const char* why) {
    if (!ok) {
        throw std::runtime_error(why);
    }
}

/**
 * @brief Checks both parameter directions, native integration and packed rendering.
 * @param b Result of shell creation.
 * @param volume Exact enclosed volume.
 * @param area Exact exterior area.
 */
void Inspect(const Body& b, double volume, double area) {
    Require(b && b.Check() && b.Shell().IsClosedManifold(), "invalid partition topology");
    Require(std::abs(b.Volume() - volume) < 1.e-9 && std::abs(b.Area() - area) < 1.e-9, "mass");
    const auto& s = b.Shell();
    for (unsigned i = 0; i < s.uses_.size(); ++i) {
        const auto& u = s.uses_[i];
        for (double t : {0., .27, .5, .78, 1.}) {
            const auto uv = s.TrimPoint(i, t).value();
            const auto p  = s.FacePoint(s.loops_[u.loop_].face_, uv).value();
            const auto q  = s.EdgePoint(u.edge_, s.edges_[u.edge_].x == i ? t : 1. - t).value();
            Require(glm::distance(p, q) < 1.e-10, "trim interval");
        }
    }
    const auto held = HeldKernel::Hold(b);
    Require(b.Triangulate(.01) && held && held->DisplayPlan(.01), "mesh or display plan");
    std::string step;
    Require(SaveGeometry(b, GeometryFormat::STEP, step), "write STEP");
    const auto loaded = LoadGeometry(step);
    Require(loaded && loaded.bodies_.size() == 1, "import STEP");
    const auto& copy = loaded.bodies_.front();
    Require(
        copy.Check() && copy.Shell().edges_.size() == s.edges_.size() &&
            copy.Shell().faces_.size() == s.faces_.size() &&
            std::abs(copy.Volume() - volume) < 1.e-9 && std::abs(copy.Area() - area) < 1.e-9 &&
            copy.Triangulate(.025),
        "lost STEP partition");
}

/**
 * @brief Builds two polynomial roof patches with a nonplanar common cubic boundary.
 * @details The two outer rails lie at Z=4 and the middle rail has mean height 4.6.
 * Linear transverse interpolation gives an exact mean height of 4.3.
 */
void CurvedSeam() {
    const std::array<P, 10> pts{
        {{0., 0., 0.},
         {16., 0., 0.},
         {16., 6., 0.},
         {0., 6., 0.},
         {0., 0., 4.},
         {16., 0., 4.},
         {16., 6., 4.},
         {0., 6., 4.},
         {8., 0., 4.},
         {8., 6., 4.}}
    };
    const std::array<P, 4> seam{
        {pts[8], {10., 2., 4.8}, {7., 4., 5.6}, pts[9]}
    };
    const auto roof = [&](bool right) {
        std::array<glm::dvec4, 8> net;
        for (unsigned j = 0; j < 4; ++j) {
            net[2 * j + !right] = glm::dvec4(seam[j], 1.);
            net[2 * j + right]  = glm::dvec4(right ? 16. : 0., seam[j].y, 4., 1.);
        }
        return Surface::Nurbs(*Basis::Uniform(1), *Basis::Uniform(3), net);
    };
    const auto               left = roof(false), right = roof(true);
    std::vector<TrimmedFace> faces{
        { left, false, {4, 8, 9, 7}, {}},
        {right, false, {8, 5, 6, 9}, {}}
    };
    for (const auto& r : {
             R{0, 3, 2, 1},
             R{0, 1, 5, 8, 4},
             R{1, 2, 6, 5},
             R{2, 3, 7, 9, 6},
             R{3, 0, 4, 7}
    }) {
        const auto p = pts[r.front()];
        faces.push_back({Flat(p, pts[r[1]] - p, pts[r.back()] - p), false, r, {}});
    }
    const std::array curves{
        CurveEdge{{8, 9}, left.IsoCurveChecked(0, 1.).value()}
    };
    const auto body = Body::FromPatches(pts, faces, curves);
    Require(
        body && body.Check() && body.Shell().IsClosedManifold() && body.Triangulate(.025) &&
            std::abs(body.Volume() - 96. * 4.3) < 1.e-9,
        "nonplanar seam");
    std::size_t work = 4096;
    Require(
        Detail::SeparateSeam(body.Shell(), 0, 1, 1.e-10, work) &&
            Detail::SeparateSeam(body.Shell(), 1, 0, 1.e-10, work),
        "opposite sides");
    work = 0;
    Require(!Detail::SeparateSeam(body.Shell(), 0, 1, 1.e-10, work), "unbounded work");
    faces[1].surface_ = left;
    Require(!Body::FromPatches(pts, faces, curves), "coincident sheets");
}

/**
 * @brief Compares coincident stock with SMLib MakeVertexSplitEdge results.
 * @param path Completed rows from partition-smlib.cc.
 */
void Compare(const char* path) {
    std::ifstream file(path);
    unsigned      count = 0, exact = 0;
    double        fraction, area, volume;
    unsigned      manifold, vertices, edges, faces;
    P             p;
    while (file >> fraction >> manifold >> vertices >> edges >> faces >> p.x >> p.y >> p.z >>
           area >> volume) {
        ++count;
        Require(count <= 256 && fraction == double(count) / 257., "native row order");
        const auto  b     = Stock(fraction, false, count % 2);
        const auto& shell = b.Shell();
        Require(
            b && b.Check() && shell.IsClosedManifold() && manifold == 1 &&
                shell.vertices_.size() == vertices && shell.edges_.size() == edges &&
                shell.faces_.size() == faces && shell.vertices_.back() == p && b.Triangulate(.02),
            "native incidence");
        Require(
            std::abs(b.Area() - area) < 1.e-9 && std::abs(b.Volume() - volume) < 1.e-9 &&
                glm::distance(b.Centroid(), P(8, 4, 2)) < 1.e-10,
            "native mass");
        exact += b.Area() == area && b.Volume() == volume;
    }
    Require(file.eof() && count == 256, "missing native rows");
    std::cout << "native=" << count << " equal_area_volume=" << exact << '\n';
}
}

/**
 * @brief Tests tensor adjacency, curves, failed edits and optional SMLib rows.
 * @param argc Program name and optional row file.
 * @param argv Input arguments.
 * @return Zero on success.
 */
int main(int argc, char** argv) {
    try {
        CurvedSeam();
        for (bool patch : {false, true}) {
            for (bool reverse : {false, true}) {
                for (double t : {.5, .211, .4999999999999998}) {
                    Inspect(Stock(t, patch, reverse), 512., 448.);
                    const auto cuts =
                        t == .211 ? std::vector<double>{.211, .437, .892} : std::vector<double>{t};
                    Inspect(
                        Sector(reverse, 3, cuts, patch),
                        4. * std::numbers::pi,
                        16. + 6. * std::numbers::pi);
                }
                Inspect(
                    Sector(reverse, 0, {}, patch),
                    4. * std::numbers::pi,
                    16. + 6. * std::numbers::pi);
                Require(
                    !Stock(.5, patch, reverse, .01) && !Stock(0., patch, reverse) &&
                        !Stock(1., patch, reverse),
                    "accepted invalid interval");
            }
        }
        const auto valid = Stock(.3, true, true);
        {
            CancelToken token;
            token.Cancel();
            WorkScope scope(token);
            Require(
                !Stock(.3, true, true) && valid.Triangulate(.01).status_ == MeshStatus::CANCELLED,
                "cancel");
        }
        Require(valid.Check() && valid.Triangulate(.01), "cancel changed source");
        if (argc == 2) {
            Compare(argv[1]);
        }
        std::cout << "partitions=28 curved_seam=1 invalid=13 cancellation=ok\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
