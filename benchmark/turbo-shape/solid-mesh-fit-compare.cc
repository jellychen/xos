/**
 * @file solid-mesh-fit-compare.cc
 * @brief Exercises mesh repair and conversion against detached indexed inputs.
 */

#include "solid/blend/blend.h"
#include "solid/boolean/boolean.h"
#include "solid/historical/body-history.h"
#include "solid/mesh/fit.h"
#include "solid/mesh/profile.h"
#include "solid/offset/offset.h"
#include "solid/split/split.h"
#include "solid/topo/round-profile.h"
#include "solid/runtime/work-scope.h"
#include "solid/topo/shell-audit.h"

#include <array>
#include <chrono>
#include <cmath>
#include <iomanip>
#include <iostream>
#include <limits>
#include <numbers>
#include <stdexcept>
#include <string_view>

namespace {
using namespace XOS::TS::Solid;
using Point    = glm::dvec3;
using Triangle = glm::uvec3;

/**
 * @brief Keeps all structural checks active in optimized configurations.
 * @param test Required predicate.
 * @param message Reason for failure.
 * @throws std::runtime_error On failure.
 */
void Require(bool test, const char* message) {
    if (!test) {
        throw std::runtime_error(message);
    }
}

/**
 * @brief Checks all returned bodies, mesh generation and snapshot identity.
 * @param fit Rebuilt shells in source order.
 */
void Check(const MeshReconstruction& fit) {
    Require(fit.Volume() > 0. && !fit.shells_.empty(), "mass");
    BodyHistory history(2);
    const auto  stock = Box({1., 2., 3.});
    for (const auto& body : fit.shells_) {
        Require(body.Check(CheckLevel::ALL) && body.Shell().IsClosedManifold(), "shell");
        const auto bounds = body.Bounds();
        Require(bool(bounds), "bounds");
        const auto mesh = body.Triangulate(.01, bounds->first);
        Require(bool(mesh), "display mesh");
        Require(
            history.Commit(stock) && history.Commit(body) && history.Undo() &&
                &history.Current().Shell() == &stock.Shell() && !history.Commit({}) &&
                history.Redo() && &history.Current().Shell() == &body.Shell(),
            "rollback");
    }
}

/**
 * @brief Emits all repair counts plus every ordered coordinate and index.
 * @param mesh Detached repair result.
 */
void Write(const MeshRepair& mesh) {
    const auto& r = mesh.report_;
    Require(r.triangles_after_ == mesh.triangles_.size(), "repair count");
    std::cout << " repair";
    for (auto n :
         {r.triangles_before_,
          r.triangles_after_,
          r.facets_doubled_,
          r.edges_split_,
          r.facets_unhooked_,
          r.holes_filled_,
          r.triangles_added_,
          r.pieces_removed_,
          r.triangles_removed_,
          r.slivers_removed_,
          r.folds_laid_flat_,
          r.corners_merged_,
          r.open_edges_,
          r.crowded_edges_,
          r.sheets_left_open_,
          std::size_t(r.shells_sharing_edges_),
          mesh.positions_.size()}) {
        std::cout << ' ' << n;
    }
    for (auto p : mesh.positions_) {
        std::cout << ' ' << p.x << ' ' << p.y << ' ' << p.z;
    }
    for (auto t : mesh.triangles_) {
        std::cout << ' ' << t.x << ' ' << t.y << ' ' << t.z;
    }
}

/**
 * @brief Emits topology counts, area, signed material volume and all boundary vertices.
 * @param fit Verified material model.
 */
void Write(const MeshReconstruction& fit) {
    TopologyCounts counts{};
    double         area = 0.;
    for (const auto& body : fit.shells_) {
        const auto c = body.Counts();
        counts.vertices_ += c.vertices_;
        counts.edges_ += c.edges_;
        counts.faces_ += c.faces_;
        area += body.Area();
    }
    std::cout << (fit.kind_ == ReconstructionKind::ANALYTIC ? " Analytic" : " Faceted") << " true "
              << counts.vertices_ << ' ' << counts.edges_ << ' ' << counts.faces_ << ' ' << area
              << ' ' << fit.Volume();
    for (const auto& body : fit.shells_) {
        for (auto p : body.Shell().vertices_) {
            std::cout << ' ' << p.x << ' ' << p.y << ' ' << p.z;
        }
    }
}

/**
 * @brief Tests the raw streaming interface, recording conversion time separately from checks.
 * @return Zero when all records were consumed, one on malformed input.
 */
int Compare() {
    using Clock = std::chrono::steady_clock;
    std::cout << std::setprecision(17);
    unsigned        id;
    Clock::duration elapsed{};
    while (std::cin >> id) {
        char        op;
        double      tolerance;
        std::size_t n, m;
        if (!(std::cin >> op >> tolerance >> n >> m) || n > 3000000 || m > 1000001) {
            return 1;
        }
        std::vector<Point>    points(n);
        std::vector<Triangle> tris(m);
        for (auto& p : points) {
            if (!(std::cin >> p.x >> p.y >> p.z)) {
                return 1;
            }
        }
        for (auto& t : tris) {
            if (!(std::cin >> t.x >> t.y >> t.z)) {
                return 1;
            }
        }
        std::cout << id;
        const auto start = Clock::now();
        if (op == 'R') {
            auto result = RepairMesh(points, tris);
            elapsed += Clock::now() - start;
            if (result) {
                Write(*result);
            } else {
                std::cout << " refused";
            }
        } else if (op == 'C') {
            auto result = ReconstructMesh(points, tris, tolerance);
            elapsed += Clock::now() - start;
            if (result) {
                Check(*result);
                Write(*result);
            } else {
                std::cout << " refused";
            }
        } else {
            return 1;
        }
        std::cout << '\n';
    }
    std::cerr << "mesh_fit_us=" << std::chrono::duration<double, std::micro>(elapsed).count()
              << '\n';
    return std::cin.eof() ? 0 : 1;
}

/**
 * @brief Checks editing, seam rejection, face ancestry and undo on reconstructed circles.
 * @param hollow True for a through bore in a closed shell.
 */
void EditRound(bool hollow) {
    constexpr unsigned    n      = 32;
    constexpr double      height = 8.;
    const double          bore   = hollow ? 2. : 0.;
    std::vector<Point>    points;
    std::vector<Triangle> triangles;
    for (double level : {0., height}) {
        for (double radius : {4., bore}) {
            if (!radius) {
                points.emplace_back(0., 0., level);
                continue;
            }
            for (unsigned i = 0; i < n; ++i) {
                const auto angle = 2. * std::numbers::pi * i / n;
                points.emplace_back(radius * std::cos(angle), radius * std::sin(angle), level);
            }
        }
    }
    const auto stride = hollow ? 2 * n : n + 1;
    const auto quad   = [&](unsigned a, unsigned b, unsigned c, unsigned d) {
        triangles.emplace_back(a, b, c);
        triangles.emplace_back(a, c, d);
    };
    for (unsigned i = 0; i < n; ++i) {
        const auto j = (i + 1) % n;
        quad(i, j, j + stride, i + stride);
        if (hollow) {
            quad(i + n, i + n + stride, j + n + stride, j + n);
            quad(i, i + n, j + n, j);
            quad(i + stride, j + stride, j + n + stride, i + n + stride);
        } else {
            triangles.emplace_back(n, j, i);
            triangles.emplace_back(n + stride, i + stride, j + stride);
        }
    }
    const auto fit   = ReconstructMesh(points, triangles, .03);
    const auto split = ReconstructMesh(points, triangles, .03, RoundWalls::SPLIT);
    Require(fit && split && fit->Single() && split->Single(), "round conversion");
    Check(*fit);
    Check(*split);
    const auto&  body    = *fit->Single();
    const double area    = std::numbers::pi * (16. - bore * bore);
    const auto   correct = [](const Body& result, double volume) {
        return result && result.Check(CheckLevel::ALL) && result.Shell().IsClosedManifold() &&
               std::abs(result.Volume() - volume) < 1.e-8 && result.Triangulate(.025);
    };
    Require(
        body.Counts().faces_ == (hollow ? 4u : 3u) &&
            split->Single()->Counts().faces_ == (hollow ? 6u : 4u) &&
            correct(body, height * area) && correct(*split->Single(), height * area),
        "round chart layout");
    Require(!ReconstructMesh(points, triangles, .03, static_cast<RoundWalls>(13)), "bad wall mode");
    const auto moved = OffsetFaces(body, std::array<std::size_t, 1>{2}, 1.);
    Require(correct(moved, 9. * area), "periodic cap movement");
    Require(
        correct(
            OffsetFaces(body, std::array<std::size_t, 1>{1}, .5),
            std::numbers::pi * height * (4.5 * 4.5 - bore * bore)),
        "periodic outer movement");
    if (hollow) {
        Require(
            correct(
                OffsetFaces(body, std::array<std::size_t, 1>{3}, .5),
                std::numbers::pi * height * (16. - 1.5 * 1.5)),
            "periodic inner movement");
    }
    const auto cut = DivideBody(
        body,
        PlaneForm{
            {0., 0., 3.},
            {1., 0., 0.},
            {0., 1., 0.}
    });
    Require(cut && cut->pieces_.size() == 2, "periodic split");
    for (unsigned j = 0; j < 2; ++j) {
        const auto& piece = cut->pieces_[j];
        Require(
            correct(piece.body_, area * (j ? 5. : 3.)) &&
                piece.faces_.size() == body.Counts().faces_ && piece.faces_[j * 2] == j * 2 &&
                !piece.faces_[(1 - j) * 2] && piece.faces_[1] == 1 &&
                (!hollow || piece.faces_[3] == 3),
            "periodic split ancestry");
    }
    const auto common = Boolean(body, Cylinder(3., height), BoolOp::INTERSECT);
    Require(
        common && common->size() == 1 &&
            correct(common->front(), std::numbers::pi * height * (9. - bore * bore)),
        "coaxial intersection");
    unsigned rims = 0;
    for (std::size_t i = 0; i < body.Counts().edges_; ++i) {
        const auto id      = Detail::RoundRim(body, i);
        const auto chamfer = Chamfer(body, i, .2);
        const auto round   = Fillet(body, i, .2);
        if (id == 4) {
            Require(!chamfer && !round, "parameter seam is not a physical edge");
            continue;
        }
        ++rims;
        Require(
            chamfer && round && chamfer.Check(CheckLevel::ALL) && round.Check(CheckLevel::ALL),
            "circular edit");
    }
    Require(rims == (hollow ? 4u : 2u), "rim count");
    BodyHistory history;
    Require(
        history.Commit(body) && history.Commit(moved) && history.Undo() &&
            &history.Current().Shell() == &body.Shell() && history.Redo() &&
            &history.Current().Shell() == &moved.Shell(),
        "periodic edit rollback");
}

/**
 * @brief Rejects incomplete contour records before interpreting sketch variants.
 */
void CheckContours() {
    using namespace Detail::Fit;
    std::vector<std::vector<glm::dvec2>>    rings(1);
    std::vector<std::vector<SketchSegment>> fitted;
    double                                  perimeter = 0.;
    const auto sweep = [&] { return SweepLoops(rings, fitted, {}, 2., true, perimeter); };
    Require(!sweep(), "missing fitted contour");
    fitted.resize(1);
    Require(!sweep(), "empty contour");

    for (int i = 0; i < 16; ++i) {
        const double angle = i * std::numbers::pi / 8.;
        rings[0].emplace_back(std::cos(angle), std::sin(angle));
    }
    const auto nan = std::numeric_limits<double>::quiet_NaN();
    Require(
        FitContour(rings[0], nan, 1.e-8).empty() && FitContour(rings[0], .1, nan).empty(),
        "nonfinite contour threshold");
    fitted[0] = {
        PlanarLine{rings[0][0], rings[0][1]}
    };
    Require(!sweep(), "single line");
    fitted[0] = {
        CircularArc{{}, 1., 0., std::numbers::pi}
    };
    Require(!sweep(), "single partial turn");
    fitted[0] = {PlanarCubic{}, PlanarCubic{}};
    Require(!sweep(), "unsupported contour");
    fitted[0]       = FitContour(rings[0], .1, 1.e-8);
    const auto body = sweep();
    Require(
        fitted[0].size() == 1 && body && body.Shell().IsClosedManifold() &&
            std::abs(body.Volume() - 2. * std::numbers::pi) < 1.e-10,
        "complete turn");
}

/**
 * @brief Verifies a repaired tetrahedron against exact mass and independent fan checks.
 */
void Smoke() {
    CheckContours();
    EditRound(false);
    EditRound(true);
    std::vector<Point> p{
        {0, 0, 0},
        {3, 0, 0},
        {0, 4, 0},
        {0, 0, 5}
    };
    const std::array<Triangle, 3> open{
        {{0, 2, 1}, {0, 1, 3}, {0, 3, 2}}
    };
    Require(!ReconstructMesh(p, open, .01), "open conversion");
    const auto fixed = RepairMesh(p, open);
    Require(
        fixed && fixed->report_.Closed() && fixed->report_.holes_filled_ == 1 &&
            Detail::ClosedTriangleFans(p.size(), fixed->triangles_),
        "closed fan");
    const auto body = ReconstructMesh(fixed->positions_, fixed->triangles_, .01);
    Require(body && body->Single() && std::abs(body->Volume() - 10.) < 1.e-10, "tetra volume");
    Check(*body);
    const std::array<Point, 5> bow{
        {{0, 0, 0}, {1, 0, 0}, {0, 1, 0}, {-1, 0, 0}, {0, -1, 0}}
    };
    const std::array<Triangle, 2> separate{
        {{0, 1, 2}, {0, 3, 4}}
    };
    Require(!RepairMesh(bow, separate), "disconnected open fans");
    const std::array<Triangle, 2> joined{
        {{0, 1, 2}, {0, 2, 3}}
    };
    const auto sheet = RepairMesh(bow, joined);
    Require(sheet && sheet->report_.open_edges_ == 4, "connected open fan");
    int polls = 0;
    Require(
        !RepairMesh(p, open, [&] { return ++polls == 3; }) && polls == 3, "callback cancellation");
    auto invalid = p;
    invalid[0].x = std::numeric_limits<double>::quiet_NaN();
    Require(
        !RepairMesh(invalid, open) && !ReconstructMesh(invalid, fixed->triangles_, .01),
        "bad point");
    Stop      stop;
    WorkScope scope(stop);
    stop.Request();
    Require(!RepairMesh(p, open) && !ReconstructMesh(p, fixed->triangles_, .01), "cancelled");
}
}

/**
 * @brief Runs the smoke suite or the two source mesh comparison streams.
 * @param argc Argument count.
 * @param argv Optional --compare.
 * @return Process exit status.
 */
int main(int argc, char** argv) {
    if (argc == 2 && std::string_view(argv[1]) == "--compare") {
        return Compare();
    }
    Smoke();
    std::cout << "mesh fit smoke passed\n";
}
