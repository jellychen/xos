/**
 * @file solid-split-test.cc
 * @brief Checks ordered face subdivisions, manifold invariants and independent side witnesses.
 */

#include <solid/solid.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <numbers>
#include <numeric>
#include <string_view>
#include <glm/geometric.hpp>

namespace {

using namespace XOS::TS::Solid;
using Point   = glm::dvec3;
using Corners = std::vector<std::array<long long, 3>>;

constexpr Point                      kX(1., 0., 0.), kY(0., 1., 0.), kZ(0., 0., 1.);
constexpr std::array<std::size_t, 6> kOrder{5, 2, 0, 3, 1, 4};

/**
 * @brief Keeps checks active in optimized builds.
 * @param valid Required condition.
 * @param label Failed geometric invariant.
 */
void Check(bool valid, const char* label) {
    if (!valid) {
        std::cerr << label << '\n';
        std::exit(1);
    }
}

/**
 * @brief Checks missed tools, atomic failure, tolerances, holes and swept curves.
 */
void SpecialCases() {
    const auto      body = Box(Point(10.));
    const PlaneForm a{3. * kX, kY, kZ}, b{7. * kX, kY, kZ}, miss{12. * kX, kY, kZ}, bad{{}, kY, kY};
    const auto      cuts = SplitFaces(body, kOrder, std::array{miss, a, miss, b, miss});
    Check(cuts && cuts->body_.Counts().faces_ == 14, "skipping valid misses");
    Check(
        !SplitFaces(body, kOrder, std::array{a, bad}) && body.Counts().faces_ == 6 &&
            body.Shell().IsClosedManifold(),
        "invalid second tool changed original");
    Check(!SplitFaces(body, kOrder, std::array{miss, miss}), "miss generated a seam");
    const auto single = SplitFaces(body, std::array<std::size_t, 1>{0}, std::array{a, a, b});
    Check(
        single && single->added_[0] == 2 && single->body_.Counts().faces_ == 8 &&
            single->body_.Shell().IsClosedManifold(),
        "repeated tool on a single selection");

    const auto oblique = SplitFaces(
        body,
        kOrder,
        std::array{
            a, PlaneForm{4. * kY, kZ, kX + .25 * kY}
    });
    Check(
        oblique && oblique->body_.Counts().faces_ == 16 &&
            oblique->body_.Shell().IsClosedManifold(),
        "crossing oblique seams");
    const BodyQuery query(body);
    std::size_t     left = 6, right = 6;
    for (auto id : kOrder) {
        const auto p = query.FaceInternalPoint(id);
        Check(p.has_value(), "box witness");
        if (p->x == 0.) {
            left = id;
        } else if (p->x == 10.) {
            right = id;
        }
    }
    Check(left < 6 && right < 6, "box ends");
    const std::array ids{right, left, right, std::size_t(99)};
    const auto       sides = query.SplitPieceSides(ids, a);
    Check(
        sides && sides->fields_ == std::vector{FieldKind::PLANE} && sides->sides_[0][0] == true &&
            sides->sides_[1][0] == false && sides->sides_[2] == sides->sides_[0] &&
            !sides->sides_[3][0],
        "index stability");
    const auto touch = query.SplitPieceSides(ids, PlaneForm{1.e-6 * kX, kY, kZ});
    Check(touch && !touch->sides_[1][0] && !query.SplitPieceSides(ids, bad), "uncertain sign");
    const auto face = query.SplitPieceSides(ids, SplitFaceTool{body, right});
    Check(
        face && face->fields_[0] == FieldKind::FACE && !face->sides_[0][0] &&
            face->sides_[1][0] == false && !query.SplitPieceSides(ids, SplitFaceTool{body, 9}),
        "face tool");

    const double turn = 2. * std::numbers::pi;
    const auto   line = PlanarLine{
          {{5., 4.}, {5., 6.}}
    };
    const auto cubic = PlanarCubic{
        {{5., 0.}, {5., 2.}, {5., 8.}, {5., 10.}}
    };
    const std::array<std::vector<SketchSegment>, 5> chains{
        {{line},
         {CircularArc{{0., 5.}, 7., .7, turn}},
         {CircularArc{{0., 5.}, 7., .7, -turn}},
         {cubic},
         {PlanarLine{{{-2., -2.}, {6., -2.}}},
          PlanarLine{{{6., -2.}, {6., 12.}}},
          PlanarLine{{{6., 12.}, {-2., 12.}}},
          PlanarLine{{{-2., 12.}, {-2., -2.}}}}}
    };
    const auto sketch = query.SplitPieceSides(ids, SketchCuts{{}, chains, -kZ});
    Check(
        sketch && sketch->fields_ ==
                      std::vector{
                          FieldKind::CURVE,
                          FieldKind::LOOP,
                          FieldKind::LOOP,
                          FieldKind::CURVE,
                          FieldKind::LOOP},
        "sketch fields");
    for (std::size_t i = 0; i < chains.size(); ++i) {
        Check(
            sketch->sides_[0][i] == false && sketch->sides_[1][i] == true && !sketch->sides_[3][i],
            "loop orientation or tangent continuation");
    }
    const auto tilted = query.SplitPieceSides(ids, SketchCuts{{}, chains, Point(.05, 0., 1.)});
    Check(tilted && tilted->sides_ == sketch->sides_, "oblique extrusion");
    Check(!query.SplitPieceSides(ids, SketchCuts{{}, chains, kX}), "parallel sweep");
    const std::array<std::vector<SketchSegment>, 1> empty{};
    Check(!query.SplitPieceSides(ids, SketchCuts{{}, empty}), "empty chain");

    const auto      tube = Tube(6., 5.5, 10.);
    const BodyQuery annulus(tube);
    const BodyQuery inner(Box(Point(.25), Point(1., 1., 20.)));
    for (std::size_t id = 2; id < tube.Counts().faces_; ++id) {
        const auto  tool    = inner.SplitPieceSides(kOrder, SplitFaceTool{tube, id});
        const auto* support = tube.Shell().geometry_->surfaces_[id].CylinderSupport();
        Check(tool && support && tool->sides_[0][0] == (support->radius_ < 6.), "bore orientation");
    }
    for (std::size_t i = 0; i < 2; ++i) {
        const auto p = annulus.FaceInternalPoint(i);
        Check(p && std::hypot(p->x, p->y) > 5.5 && std::hypot(p->x, p->y) < 6., "point in bore");
    }
}

/**
 * @brief Checks a generated imprint and optionally writes canonical faces for reference comparison.
 * @param i Reproducible box and plane number.
 * @param emit Write sorted face corners and classifications.
 * @return Time spent inside the split operation alone.
 */
std::chrono::nanoseconds Trial(unsigned i, bool emit) {
    const Point     size(16. + i % 29, 17. + i % 31, 18. + i % 37);
    const double    first = 1. + (i % 97) / 32., second = 8. + (i % 103) / 32.;
    const PlaneForm a{first * kX, kY, kZ},
        b              = i % 2 ? PlaneForm{second * kY, kZ, kX} : PlaneForm{second * kX, kY, kZ};
    const auto tools   = i % 4 < 2 ? std::array{a, b} : std::array{b, a};
    const auto source  = Box(size);
    const auto start   = std::chrono::steady_clock::now();
    const auto result  = SplitFaces(source, kOrder, tools);
    const auto elapsed = std::chrono::steady_clock::now() - start;
    Check(result && result->body_.Shell().IsClosedManifold(), "closed imprint");
    /*
     * Execute equivalent extended wire imprints with provenance. For each
     * selected source ensure that every descendant maps back to that face.
     */
    const std::array<PlacedSegment, 1> x{
        SpatialLine{first * kX, first * kX - kY}
    };
    const auto                         along = i % 2 ? kX : -kY;
    const auto                         base  = i % 2 ? second * kY : second * kX;
    const std::array<PlacedSegment, 1> next{
        SpatialLine{base, base + along}
    };
    std::array wires{
        SweptCurve{   x, kZ},
        SweptCurve{next, kZ}
    };
    if (i % 4 >= 2) {
        std::swap(wires[0], wires[1]);
    }
    const auto tracked = SplitFacesWhereCrossed(source, kOrder, std::span<const SweptCurve>(wires));
    Check(
        tracked && tracked->result_.added_ == result->added_ &&
            tracked->result_.first_ == result->first_ &&
            tracked->missed_.size() == (i % 2 ? 0 : 2) &&
            tracked->result_.body_.Shell().vertices_ == result->body_.Shell().vertices_,
        "wire imprint");
    const auto& body = result->body_;
    Check(
        std::abs(body.Volume() - source.Volume()) < 1.e-7 &&
            std::abs(body.Area() - source.Area()) < 1.e-7,
        "mass conservation");
    const auto               count = body.Counts();
    std::vector<std::size_t> ids(count.faces_);
    std::iota(ids.begin(), ids.end(), 0);
    const BodyQuery query(body), before(source);
    const auto      left = query.SplitPieceSides(ids, a), right = query.SplitPieceSides(ids, b);
    Check(
        left && right && result->first_.size() == 6 && result->added_.size() == 6, "piece ranges");
    std::vector<unsigned> visits(count.faces_);
    for (std::size_t j = 0; j < 6; ++j) {
        const auto plane = before.FacePlane(kOrder[j]);
        for (std::size_t k = 0; k <= result->added_[j]; ++k) {
            const auto id    = result->first_[j] + k;
            const auto trace = tracked->faces_[id];
            Check(
                trace.source_ == kOrder[j] && trace.split_ == (result->added_[j] != 0),
                "parent history");
            const auto point = query.FaceInternalPoint(id);
            Check(
                point && plane && ++visits[id] == 1 &&
                    std::abs(glm::dot(
                        *point - plane->origin_, glm::cross(plane->du_, plane->dv_))) < 1.e-10,
                "piece moved off parent");
        }
    }
    std::vector<std::pair<Corners, std::array<bool, 2>>> pieces;
    for (auto id : ids) {
        Check(visits[id] == 1, "orphan face");
        const auto x = left->sides_[id][0], y = right->sides_[id][0];
        Check(x && y, "undecided split face");
        Corners corners;
        for (const auto& use : body.FaceEdges(id)) {
            const auto p = body.Shell().vertices_[use.vertex_];
            Check(
                (p.x - first) * (*x ? 1. : -1.) >= -1.e-10 &&
                    (p[i % 2] - second) * (*y ? 1. : -1.) >= -1.e-10,
                "wrong side");
            std::array<long long, 3> key;
            for (int j = 0; j < 3; ++j) {
                key[j] = std::llround(32. * p[j]);
                Check(std::abs(32. * p[j] - key[j]) < 1.e-9, "off lattice");
            }
            corners.push_back(key);
        }
        std::sort(corners.begin(), corners.end());
        pieces.emplace_back(std::move(corners), std::array{*x, *y});
    }
    if (emit) {
        std::sort(pieces.begin(), pieces.end());
        auto counts = result->added_;
        std::sort(counts.begin(), counts.end());
        std::cout << i << ' ' << count.vertices_ << ' ' << count.edges_;
        for (auto n : counts) {
            std::cout << ' ' << n;
        }
        for (const auto& [points, sides] : pieces) {
            std::cout << " | " << sides[0] << ' ' << sides[1];
            for (const auto& [x, y, z] : points) {
                std::cout << ' ' << x << ' ' << y << ' ' << z;
            }
        }
        std::cout << '\n';
    }
    return std::chrono::duration_cast<std::chrono::nanoseconds>(elapsed);
}

}

/**
 * @brief Exercises both orders of parallel and orthogonal plane pairs.
 * @param argc Argument count.
 * @param argv Optional --emit to write per-face results.
 * @return Zero when every check passes.
 */
int main(int argc, char** argv) {
    SpecialCases();
    std::chrono::nanoseconds elapsed{};
    for (unsigned i = 0; i < 1024; ++i) {
        elapsed += Trial(i, argc == 2 && std::string_view(argv[1]) == "--emit");
    }
    std::cerr << "split_ns " << elapsed.count() << '\n';
}
