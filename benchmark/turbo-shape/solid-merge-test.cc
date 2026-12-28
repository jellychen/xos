/**
 * @file solid-merge-test.cc
 * @brief Verifies regularization, complete ancestry, holes and failed edits.
 */

#include <solid/solid.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <iostream>
#include <map>
#include <numeric>
#include <source_location>
#include <stdexcept>

namespace {
using namespace XOS::TS::Solid;
using Point = glm::dvec3;
constexpr Point kX{1., 0., 0.}, kY{0., 1., 0.}, kZ{0., 0., 1.};

/**
 * @brief Keeps every invariant active in release builds.
 * @param valid Expected condition.
 * @param at Source location on failure.
 */
void Check(bool valid, std::source_location at = std::source_location::current()) {
    if (!valid) {
        throw std::runtime_error("merge invariant at line " + std::to_string(at.line()));
    }
}

/**
 * @brief Returns every edge id in reverse order, including hard edges.
 * @param body Verified input.
 * @return Full edge selection with one duplicate.
 */
std::vector<std::size_t> Edges(const Body& body) {
    std::vector<std::size_t> ids(body.Shell().edges_.size());
    std::iota(ids.rbegin(), ids.rend(), 0);
    ids.push_back(ids.front());
    return ids;
}

/**
 * @brief Confirms original corners, edge incidence, ancestry and display winding.
 * @param input Imprinted shell.
 * @param expected Reference solid before division.
 * @return Result including the source-to-destination map.
 */
MergeHistory Restore(const HeldBody& input, const Body& expected) {
    const auto&  before = input.Native();
    const auto&  shell  = before.Shell();
    MergeHistory map;
    auto         result = input.MergeFaces(Edges(before), &map);
    Check(bool(result));
    const auto& body  = result->Native();
    const auto& after = body.Shell();
    Check(body.Check() && after.IsClosedManifold() && input.Check());
    Check(after.vertices_.size() == expected.Shell().vertices_.size());
    Check(after.edges_.size() == expected.Shell().edges_.size());
    Check(after.faces_.size() == expected.Shell().faces_.size());
    Check(after.loops_.size() == expected.Shell().loops_.size());
    Check(std::abs(body.Volume() - expected.Volume()) < 1.e-11 * expected.Volume());
    Check(
        map.faces_.size() == shell.faces_.size() && map.edges_.size() == shell.edges_.size() &&
        map.vertices_.size() == shell.vertices_.size());
    std::vector<unsigned> visits(after.edges_.size());
    for (std::size_t v = 0; v < map.vertices_.size(); ++v) {
        const auto id = map.vertices_[v];
        if (id != MergeHistory::removed_) {
            Check(id < after.vertices_.size() && after.vertices_[id] == shell.vertices_[v]);
        }
    }
    for (std::size_t e = 0; e < map.edges_.size(); ++e) {
        const auto id   = map.edges_[e];
        const auto pair = before.EdgeFaces(e).value();
        const auto a = map.faces_[pair.x], b = map.faces_[pair.y];
        Check(a < after.faces_.size() && b < after.faces_.size());
        if (id == MergeHistory::removed_) {
            Check(a == b);
            continue;
        }
        Check(id < visits.size() && a != b);
        ++visits[id];
        const auto dest = body.EdgeFaces(id).value();
        Check((a == dest.x && b == dest.y) || (a == dest.y && b == dest.x));
        const auto p = after.EdgePoint(id, 0.).value(), d = after.EdgePoint(id, 1.).value() - p;
        for (double f : {0., .5, 1.}) {
            const auto q = shell.EdgePoint(e, f).value() - p;
            const auto t = glm::dot(q, d) / glm::dot(d, d);
            Check(t >= -1.e-12 && t <= 1. + 1.e-12 && glm::length(q - t * d) < 1.e-10);
        }
    }
    Check(std::ranges::all_of(visits, [](unsigned n) { return n > 0; }));
    std::map<std::pair<unsigned, unsigned>, unsigned> directed;
    double                                            six = 0.;
    for (const auto t : body.Triangles()) {
        const auto& v = after.vertices_;
        six += glm::dot(v[t.x] - v.front(), glm::cross(v[t.y] - v.front(), v[t.z] - v.front()));
        for (int j = 0; j < 3; ++j) {
            Check(++directed[{t[j], t[(j + 1) % 3]}] == 1);
        }
    }
    for (const auto& [edge, count] : directed) {
        Check(count == 1 && directed.contains({edge.second, edge.first}));
    }
    Check(std::abs(six / 6. - expected.Volume()) < 1.e-11 * expected.Volume());
    const auto imported = HeldKernel::Import(result->Export());
    Check(imported && imported->body_.Native().Shell().vertices_ == after.vertices_);
    BodyHistory history(2);
    Check(history.Commit(before) && history.Commit(body) && history.Undo());
    Check(
        &history.Current().Shell() == &shell && history.Redo() &&
        &history.Current().Shell() == &after);
    const auto original = map.edges_;
    Check(!result->MergeFaces(Edges(body), &map) && original == map.edges_);
    auto bad = Edges(before);
    bad.push_back(shell.edges_.size());
    Check(!input.MergeFaces(bad, &map) && !input.MergeFaces({}, &map) && map.edges_ == original);
    return map;
}

/**
 * @brief Joins two C-shaped faces around an aperture, refusing a retained bridge.
 */
void Aperture() {
    std::vector<Point> points;
    for (double z : {0., 2.}) {
        for (const auto p : std::array<glm::dvec2, 12>{
                 {{0, 0},
                  {3, 0},
                  {6, 0},
                  {6, 6},
                  {3, 6},
                  {0, 6},
                  {1, 1},
                  {1, 5},
                  {3, 5},
                  {5, 5},
                  {5, 1},
                  {3, 1}}
        }) {
            points.emplace_back(p, z);
        }
    }
    std::vector<PlanarFace> faces;
    for (unsigned z : {0u, 12u}) {
        for (std::vector<unsigned> ring : {
                 std::vector<unsigned>{0, 1, 11, 6, 7, 8,  4,  5},
                 std::vector<unsigned>{1, 2,  3, 4, 8, 9, 10, 11}
        }) {
            for (auto& v : ring) {
                v += z;
            }
            if (!z) {
                std::ranges::reverse(ring);
            }
            faces.emplace_back().outer_ = std::move(ring);
        }
    }
    for (const auto& ring : {
             std::array<unsigned, 4>{0, 2, 3,  5},
              std::array<unsigned, 4>{6, 7, 9, 10}
    }) {
        for (unsigned i = 0; i < 4; ++i) {
            const auto a = ring[i], b = ring[(i + 1) % 4];
            auto&      rim = faces.emplace_back().outer_;
            rim.push_back(a);
            if (points[a].x != points[b].x) {
                const auto mid = std::max(a, b) == 10 && std::min(a, b) == 6 ? 11u : a + 1;
                rim.insert(rim.end(), {mid, b, b + 12, mid + 12});
            } else {
                rim.insert(rim.end(), {b, b + 12});
            }
            rim.push_back(a + 12);
        }
    }
    const auto source = HeldKernel::Hold(Body::FromFaces(points, faces));
    Check(bool(source));
    Region region;
    region.outer_ = {
        {0, 0},
        {6, 0},
        {6, 6},
        {0, 6}
    };
    region.holes_ = {
        {{1, 1}, {1, 5}, {5, 5}, {5, 1}}
    };
    const auto original = Extrude(region, 2.);
    Check(bool(original));
    const auto map = Restore(*source, original);
    Check(std::ranges::count(map.edges_, MergeHistory::removed_) == 4);
    const auto bridge = std::ranges::find(map.edges_, MergeHistory::removed_) - map.edges_.begin();
    Check(!source->MergeFaces(std::array{std::size_t(bridge)}) && source->Check());
}
}

/**
 * @brief Reverses parallel and crossing imprints over varying box dimensions.
 * @return Zero after all independent checks pass.
 */
int main() {
    Aperture();
    constexpr std::array<std::size_t, 6> faces{5, 2, 0, 3, 1, 4};
    for (unsigned i = 0; i < 512; ++i) {
        const auto      box = Box({16. + i % 29, 17. + i % 31, 18. + i % 37});
        const PlaneForm a{(1. + (i % 97) / 32.) * kX, kY, kZ};
        const auto      second = 8. + (i % 103) / 32.;
        const auto      b = i % 2 ? PlaneForm{second * kY, kZ, kX} : PlaneForm{second * kX, kY, kZ};
        const auto cuts   = SplitFaces(box, faces, i % 4 < 2 ? std::array{a, b} : std::array{b, a});
        Check(bool(cuts));
        const auto source = HeldKernel::Hold(cuts->body_);
        Check(bool(source));
        const auto map = Restore(*source, box);
        Check(std::ranges::count(map.edges_, MergeHistory::removed_) == (i % 2 ? 12 : 8));
    }
    const auto ball = HeldKernel::Hold(Ball({}, 2.));
    Check(ball && !ball->MergeFaces(Edges(ball->Native())));
    std::cout << "512 reverse imprints, aperture, ancestry, refusals and history passed\n";
}
