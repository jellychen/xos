/**
 * @file solid-corner-test.cc
 * @brief Checks tetrahedral trims, shared endpoints, manifold fans and atomic history.
 */

#include <solid/held/held-kernel.h>
#include <solid/historical/body-history.h>
#include <solid/runtime/work-scope.h>
#include <solid/topo/shell-audit.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <iostream>
#include <limits>
#include <random>
#include <source_location>
#include <stdexcept>
#include <string>
#include <glm/geometric.hpp>

namespace {
using namespace XOS::TS::Solid;
using Point   = glm::dvec3;
using History = VertexChamferHistory;
using Kernel  = HeldKernel;

/**
 * @brief Stops immediately at the first failing predicate, even in release mode.
 * @param pass Required invariant.
 * @param where Call site.
 */
void Check(bool pass, std::source_location where = std::source_location::current()) {
    if (!pass) {
        throw std::runtime_error("vertex chamfer line " + std::to_string(where.line()));
    }
}

/**
 * @brief Checks shell topology independently of boundary creation and display packing.
 * @param body Returned body.
 * @param volume Expected analytic signed volume.
 * @param mesh Whether to check the packed render mesh too.
 */
void Inspect(const Body& body, double volume, bool mesh = true) {
    Check(body && body.Check() && body.Shell().IsClosedManifold());
    const auto& shell = body.Shell();
    Check(std::abs(body.Volume() - volume) < 1.e-10 * volume);
    Check(Detail::ClosedTriangleFans(shell.vertices_.size(), body.Triangles()));
    Check(Detail::SeparatedShell(shell.vertices_, body.Triangles(), {}, 1.e-10));
    if (mesh) {
        const auto packed = body.Triangulate();
        Check(packed && packed.triangles_.size() == body.Triangles().size());
    }
}

/**
 * @brief Checks source attribution for every edge and the three parents of every cap.
 * @param source Pre-edit body.
 * @param result Trimmed solid.
 * @param history Output maps.
 * @param cuts Original geometric plans, in pick order.
 */
void Origins(
    const Body&                source,
    const Body&                result,
    const History&             history,
    std::span<const CornerCut> cuts) {
    Check(
        history.corners_.size() == cuts.size() &&
        history.edges_.size() == result.Shell().edges_.size() &&
        history.faces_.size() == result.Shell().faces_.size());
    for (std::size_t i = 0; i < cuts.size(); ++i) {
        const auto& [face, edges] = history.corners_[i];
        Check(history.faces_.at(face) == History::kGenerated && edges == cuts[i].edges_);
        const auto uses = result.FaceEdges(face);
        Check(uses.size() == 3);
        const auto& shell = result.Shell();
        const auto  a = shell.vertices_[uses[0].vertex_], b = shell.vertices_[uses[1].vertex_],
                   c = shell.vertices_[uses[2].vertex_];
        const auto n = glm::cross(b - a, c - a);
        Check(
            glm::dot(n, Point(cuts[i].plane_)) > 0. &&
            std::abs(.5 * glm::length(n) - cuts[i].area_) < 1.e-10);
    }
    for (std::size_t i = 0; i < history.edges_.size(); ++i) {
        const auto id = history.edges_[i];
        if (id == History::kGenerated) {
            const auto pair = result.EdgeFaces(i).value();
            Check(
                history.faces_.at(pair.x) == History::kGenerated ||
                history.faces_.at(pair.y) == History::kGenerated);
            continue;
        }
        const auto old  = source.EdgeVertices(id).value();
        const auto a    = source.Shell().vertices_[old.x];
        const auto d    = source.Shell().vertices_[old.y] - a;
        const auto ends = result.EdgeVertices(i).value();
        for (auto vertex : {ends.x, ends.y}) {
            const auto   w = result.Shell().vertices_[vertex] - a;
            const double t = glm::dot(d, w) / glm::dot(d, d);
            Check(t >= -1.e-12 && t <= 1. + 1.e-12 && glm::length(w - t * d) < 1.e-10);
        }
    }
    for (std::size_t i = 0; i < history.faces_.size(); ++i) {
        const auto id = history.faces_[i];
        if (id == History::kGenerated) {
            continue;
        }
        const auto& plane = source.Shell().faces_.at(id).plane_;
        const auto  n     = glm::cross(plane.du_, plane.dv_);
        for (const auto& use : result.FaceEdges(i)) {
            Check(
                std::abs(glm::dot(n, result.Shell().vertices_[use.vertex_] - plane.origin_)) <
                1.e-10);
        }
    }
}

/**
 * @brief Verifies coincident setbacks, endpoint cuts and nonconvex material checks.
 */
void Boundaries() {
    const auto       box = Box({8., 10., 12.});
    const Point      origin{};
    const std::array pair{origin, Point(8., 0., 0.)};
    const std::array both{origin, Point(8., 10., 12.)};
    History          step;
    const auto       cut = ChamferVertices(box, pair, {4., 2., 3.}, &step);
    Inspect(cut, 952.);
    Check(cut.Shell().vertices_.size() == 11 && cut.Shell().edges_.size() == 17);
    Origins(box, cut, step, PlanVertexChamfers(box, pair, {4., 2., 3.}).value());
    const auto full = ChamferVertices(box, {&origin, 1}, {8., 10., 12.}, &step);
    Inspect(full, 800.);
    Check(full.Shell().vertices_.size() == 7);
    const auto cube    = Box(Point(8.));
    const auto all     = cube.Shell().vertices_;
    const auto clipped = ChamferVertices(cube, all, Point(4.), &step);
    Inspect(clipped, 512. - 8. * 64. / 6.);
    Check(
        clipped.Shell().vertices_.size() == 12 && clipped.Shell().edges_.size() == 24 &&
        clipped.Shell().faces_.size() == 14 && step.corners_.size() == 8);
    Origins(cube, clipped, step, PlanVertexChamfers(cube, all, Point(4.)).value());
    Inspect(ChamferVertices(box, both, {8., 10., 12.}), 640.);
    Region l;
    l.outer_ = {
        { 0, 0},
        {10, 0},
        {10, 3},
        { 3, 3},
        { 3, 9},
        { 0, 9}
    };
    const auto       elbow = Extrude(l, 6.);
    const std::array inside{Point(3., 3., 0.)};
    const std::array outside{Point(10., 3., 0.)};
    Check(elbow && !ChamferVertices(elbow, inside, Point(1.)));
    Inspect(ChamferVertices(elbow, outside, Point(1.)), elbow.Volume() - 1. / 6.);
    Region holes;
    holes.outer_ = {
        { 0,  0},
        {10,  0},
        {10, 10},
        { 0, 10}
    };
    holes.holes_ = {
        {{4, 4}, {4, 6}, {6, 6}, {6, 4}}
    };
    const auto perforated = Extrude(holes, 10.);
    Inspect(ChamferVertices(perforated, {&origin, 1}, Point(2.)), 960. - 8. / 6.);
    Check(!ChamferVertices(perforated, {&origin, 1}, Point(9.5)));
}

/**
 * @brief Checks refusal, cancellation and immutable geometry through undo and redo.
 */
void Atomic() {
    const auto       held   = Kernel::Hold(Box({8, 10, 12})).value();
    const auto&      box    = held.Native();
    const auto       before = box.Triangulate();
    const std::array pair{Point{}, Point(8., 0., 0.)};
    const Point      size(1., 2., 3.);
    History          step;
    step.faces_.push_back(123);
    const auto run     = [&] { return Kernel::ChamferVertices(held, pair, size, &step); };
    const auto counter = CancelToken::AfterPolls(UINT64_MAX);
    {
        const WorkScope scope(counter);
        Check(bool(run()));
    }
    const auto polls = counter.Polls().value();
    Check(polls > 4);
    const auto saved     = step;
    const auto unchanged = [&] {
        return step.corners_ == saved.corners_ && step.faces_ == saved.faces_ &&
               step.edges_ == saved.edges_;
    };
    for (unsigned i = 1; i <= polls; ++i) {
        const auto      token = CancelToken::AfterPolls(i);
        const WorkScope scope(token);
        Check(!run() && token.Polls() == i && unchanged());
    }
    for (Point d :
         {Point(0.),
          Point(-1.),
          Point(NAN),
          Point(INFINITY),
          Point(9., 1., 1.),
          Point(4.00001, 1., 1.)}) {
        Check(!Kernel::ChamferVertices(held, pair, d, &step) && unchanged());
    }
    const std::array duplicate{Point{}, Point(.001, 0., 0.)};
    const std::array remote{Point(1., 0., 0.)};
    const std::array bad{Point(NAN)};
    Check(
        !ChamferVertices(box, duplicate, size, &step) &&
        !ChamferVertices(box, remote, size, &step) && !ChamferVertices(box, {}, size, &step) &&
        !ChamferVertices(box, bad, size, &step) && !ChamferVertices({}, pair, size, &step) &&
        unchanged());
    const auto result = run().value();
    Inspect(result.Native(), 958.);
    BodyHistory undo;
    Check(
        undo.Commit(box) && undo.Commit(result.Native()) && undo.Undo() &&
        &undo.Current().Shell() == &box.Shell());
    const auto restored = undo.Current().Triangulate();
    Check(
        restored && before.positions_ == restored.positions_ &&
        before.normals_ == restored.normals_ && before.uvs_ == restored.uvs_ &&
        before.triangles_ == restored.triangles_ && before.weld_ == restored.weld_);
    Check(undo.Redo() && &undo.Current().Shell() == &result.Native().Shell());
}

/**
 * @brief Compares simultaneous random cuts with closed-form volume and incidence counts.
 * @param count Number of independently sized and translated boxes.
 */
void Stress(unsigned count) {
    std::mt19937 rng(735319);
    const auto   draw = [&] { return std::uniform_real_distribution<double>(.5, 3.)(rng); };
    for (unsigned i = 0; i < count; ++i) {
        const Point extent(8. + draw(), 8. + draw(), 8. + draw());
        const Point corner(-draw(), draw(), -draw());
        const Point sizes(draw(), draw(), draw());
        const auto  box   = Box(extent, corner);
        auto        picks = box.Shell().vertices_;
        std::shuffle(picks.begin(), picks.end(), rng);
        picks.resize(1 + i % 8);
        History      history;
        const auto   body = ChamferVertices(box, picks, sizes, &history);
        const double volume =
            extent.x * extent.y * extent.z - picks.size() * sizes.x * sizes.y * sizes.z / 6.;
        Inspect(body, volume, i % 64 == 0);
        Check(
            body.Shell().vertices_.size() == 8 + 2 * picks.size() &&
            body.Shell().edges_.size() == 12 + 3 * picks.size() &&
            body.Shell().faces_.size() == 6 + picks.size());
        Origins(box, body, history, PlanVertexChamfers(box, picks, sizes).value());
    }
}
}

/**
 * @brief Runs release checks and an optional extended stress sample.
 * @param argc Argument count.
 * @param argv Optional number of edited solids.
 * @return Zero after every assertion passes.
 */
int main(int argc, char** argv) {
    const unsigned count = argc > 1 ? std::stoul(argv[1]) : 1024;
    Boundaries();
    Atomic();
    Stress(count);
    std::cout << "vertex chamfer ok " << count << '\n';
}
