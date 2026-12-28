/**
 * @file solid-sew-test.cc
 * @brief Audits mixed-source solids, holes, split trims and undo ownership.
 */

#include <solid/solid.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <iostream>
#include <limits>
#include <map>
#include <random>
#include <source_location>
#include <stdexcept>

namespace {
using namespace XOS::TS::Solid;
using Kernel = HeldKernel;
using Point  = glm::dvec3;
using Parts  = std::vector<HeldSheet>;

/**
 * @brief Diagnoses a failed invariant with its source line.
 * @param ok Required condition.
 * @param site Call location.
 */
void Require(bool ok, std::source_location site = std::source_location::current()) {
    if (!ok) {
        throw std::runtime_error("stitch invariant at line " + std::to_string(site.line()));
    }
}

/**
 * @brief Picks a single face from an independent snapshot.
 * @param body Owner.
 * @param id Native face slot.
 * @return Checked face sheet.
 */
HeldSheet Select(Body body, std::size_t id) {
    auto source = Kernel::Hold(std::move(body));
    Require(bool(source));
    auto sheet = Kernel::CopyFacesByIndex(*source, std::array{id});
    Require(sheet && sheet->Incidence().CheckStructure());
    return std::move(*sheet);
}

/**
 * @brief Confirms the published geometry independently of its sewing adjacency.
 * @param sheet New closed entity.
 * @param volume Expected material volume.
 * @param faces Expected number of planar patches.
 */
void Verify(const HeldSheet& sheet, double volume, std::size_t faces) {
    const auto held = sheet.ClosedBody();
    Require(held && sheet.Rims().empty() && sheet.Incidence().CheckStructure());
    const auto& body  = held->Native();
    const auto& shell = body.Shell();
    Require(shell.faces_.size() == faces && body.Check() && shell.IsClosedManifold());
    Require(std::abs(body.Volume() - volume) < 1.e-11 * volume);
    std::map<std::pair<unsigned, unsigned>, int> directed;
    double                                       six = 0.;
    for (const auto& triangle : body.Triangles()) {
        const auto& p = shell.vertices_;
        six += glm::dot(
            p[triangle.x] - p.front(),
            glm::cross(p[triangle.y] - p.front(), p[triangle.z] - p.front()));
        for (int k = 0; k < 3; ++k) {
            const auto a = triangle[k], b = triangle[(k + 1) % 3];
            Require(a != b && ++directed[{a, b}] == 1);
        }
    }
    for (const auto& [edge, count] : directed) {
        Require(count == 1 && directed.contains({edge.second, edge.first}));
    }
    Require(std::abs(six / 6. - volume) < 1.e-11 * volume);
    const auto mesh = sheet.Triangulate();
    Require(mesh && mesh.triangles_.size() == body.Triangles().size());
    for (std::size_t i = 0; i < faces; ++i) {
        Require(sheet.ExactFace(i) && sheet.Reversed(i) == false);
    }
}

/**
 * @brief Runs randomized permutations with independent sources and mixed orientations.
 * @param make Constructs a new source snapshot.
 * @param rng Fixed test generator.
 */
template <class Factory>
void Permute(Factory make, std::mt19937& rng) {
    const auto reference = make();
    Require(bool(reference));
    const auto n = reference.Shell().faces_.size();
    Parts      parts;
    for (std::size_t f = 0; f < n; ++f) {
        parts.push_back(Select(make(), f));
    }
    for (unsigned i = 0; i < 128; ++i) {
        std::shuffle(parts.begin(), parts.end(), rng);
        for (auto& sheet : parts) {
            if (rng() & 1) {
                auto turned = Kernel::ReverseFaces(sheet);
                Require(bool(turned));
                sheet = std::move(*turned);
            }
        }
        const auto joined = Kernel::Stitch(parts);
        Require(bool(joined));
        Verify(*joined, reference.Volume(), n);
        Require(joined->Source().Native().Shell().loops_.size() == reference.Shell().loops_.size());
        for (std::size_t f = 0; f < n; ++f) {
            const auto& source = parts[f].Source().Native();
            Require(&source.Shell() != &joined->Source().Native().Shell());
            const auto id = parts[f].Incidence().Faces().Ids().front();
            Require(source.FaceLoops(id).size() == joined->Source().Native().FaceLoops(f).size());
        }
    }
}

/**
 * @brief Joins a five-face patch to a subdivided roof and checks failure atomicity.
 */
void Roof() {
    const auto block = Kernel::Hold(Box({32, 4, 3}));
    Require(bool(block));
    std::size_t top = 0;
    while (top < 6 && block->Native().Shell().faces_[top].plane_.origin_.z != 3.) {
        ++top;
    }
    Require(top < 6);
    const auto rest = Kernel::RemoveFaces(*block, std::array{top});
    Require(rest && rest->Rims().size() == 1);
    Parts parts{*rest};
    for (unsigned i = 0; i < 32; ++i) {
        parts.push_back(Select(Box({1, 4, 3}, {double(i), 0, 0}), top));
    }
    auto joined = Kernel::Stitch(parts);
    Require(bool(joined));
    Verify(*joined, 384., 37);
    const auto& result = joined->Source().Native();
    Require(result.Shell().vertices_.size() == 70 && result.Shell().edges_.size() == 105);
    BodyHistory history(3);
    Require(history.Commit(block->Native()) && history.Commit(result) && history.Undo());

    parts.push_back(parts.back());
    Require(!Kernel::Stitch(parts));
    parts.pop_back();
    parts.pop_back();
    Require(!Kernel::Stitch(parts));
    parts.push_back(Select(Box({1, 4, 3}, {30.5, 0, 0}), top));
    Require(!Kernel::Stitch(parts));
    parts.back() = Select(Box({1, 4, 3}, {31, 0, .01}), top);
    Require(!Kernel::Stitch(parts, 1.e-5));
    Require(!Kernel::Stitch(parts, std::numeric_limits<double>::infinity()));
    Require(!Kernel::Stitch(parts, std::numeric_limits<double>::quiet_NaN()));
    Require(
        &history.Current().Shell() == &block->Native().Shell() && history.Redo() &&
        &history.Current().Shell() == &result.Shell());
    Require(rest->Rims().front().size() == 4 && block->Native().Volume() == 384.);
    parts.clear();
    Verify(*joined, 384., 37);
}

/**
 * @brief Exercises independently retained trim points, spatial lines and welded vertices.
 */
void Gaps() {
    std::size_t top       = 0;
    const auto  prototype = Box({4, 3, 2});
    while (top < 6 && prototype.Shell().faces_[top].plane_.origin_.z != 2.) {
        ++top;
    }
    Require(top < 6);

    for (double gap : {1.e-8, 7.e-5, 2.e-4}) {
        for (unsigned strips : {1u, 2u, 4u, 8u}) {
            Parts pieces;
            for (unsigned i = 0; i < 6; ++i) {
                if (i != top) {
                    pieces.push_back(Select(Box({4, 3, 2}), i));
                }
            }
            const double width = 4. / strips;
            for (unsigned i = 0; i < strips; ++i) {
                pieces.push_back(Select(Box({width, 3, 2}, {i * width, 0, gap}), top));
            }
            auto joined = Kernel::Stitch(pieces);
            Require(joined && joined->ClosedBody());
            const auto   owner  = joined->ClosedBody().value();
            const auto&  body   = owner.Native();
            const auto&  shell  = body.Shell();
            const auto   report = body.Check();
            const double actual = (2. + gap) - 2.;
            Require(report && report.largest_gap_ == actual && shell.IsClosedManifold());
            Require(body.Check(CheckLevel::ALL, 0., actual * .5).status_ == CheckStatus::GAP);
            Require(bool(body.Check(CheckLevel::ALL, 0., actual)));
            for (std::size_t i = 5; i < shell.faces_.size(); ++i) {
                Require(shell.faces_[i].plane_.origin_.z == 2. + gap);
                for (const auto& use : body.FaceEdges(i)) {
                    Require(shell.FacePoint(i, use.uv_)->z == 2. + gap);
                }
            }
            for (std::size_t i = 0; i < shell.vertices_.size(); ++i) {
                const double zone = owner.VertexTolerance(i).value();
                if (shell.vertices_[i].z == 0.) {
                    Require(zone == ZoneTolerance());
                } else {
                    Require(zone >= actual + ZoneTolerance());
                }
            }
            if (strips > 1) {
                bool found = false;
                for (std::size_t i = 0; i < shell.edges_.size(); ++i) {
                    const auto mid = shell.EdgePoint(i, .5);
                    Require(mid && body.EdgeCurve(i)->Point(.5) == mid);
                    if (mid->x == width && mid->y == 1.5 && mid->z == 2. + gap) {
                        found = true;
                    }
                }
                Require(found);
            }
            Require(!joined->Triangulate(actual * .5));
            const auto mesh = joined->Triangulate(.001);
            Require(mesh && mesh.deviation_ >= actual);
            Verify(*joined, body.Volume(), strips + 5);

            const auto saved    = owner.Export();
            auto       restored = Kernel::Import(saved);
            Require(
                restored &&
                restored->body_.Export().vertex_tolerances_ == saved.vertex_tolerances_);
            const auto& copy = restored->body_.Native();
            Require(copy.Check().largest_gap_ == actual);
            for (std::size_t i = 0; i < shell.edges_.size(); ++i) {
                const auto j = restored->edges_[i];
                Require(copy.EdgeTolerance(j) == body.EdgeTolerance(i));
                Require(copy.Shell().EdgePoint(j, .5) == shell.EdgePoint(i, .5));
            }

            auto damaged = saved;
            damaged.vertex_tolerances_[0] *= 2.;
            Require(!Kernel::Import(damaged));
            damaged = saved;
            damaged.shell_.vertices_[0].x += 1.e-7;
            Require(!Kernel::Import(damaged));
            damaged = saved;
            damaged.shell_.uses_[0].uv_.x += 1.e-6;
            Require(!Kernel::Import(damaged));

            glm::dmat4 shift(1.);
            shift[3]         = {2., 3., 4., 1.};
            const auto moved = owner.Moved(shift);
            if (gap == 1.e-8) {
                Require(
                    moved && moved->Native().Check().largest_gap_ > 0. &&
                    Kernel::Import(moved->Export()));
                shift[0].x          = -1.;
                const auto mirrored = owner.Transformed(shift);
                Require(
                    mirrored && mirrored->Native().Check() && Kernel::Import(mirrored->Export()));
            } else {
                Require(!moved);
            }
            BodyHistory history(2);
            Require(
                history.Commit(prototype) && history.Commit(body) && history.Undo() &&
                history.Redo());
            Require(
                &history.Current().Shell() == &shell &&
                history.Current().Check().largest_gap_ == actual);
        }
    }
}

/**
 * @brief Checks the retained parameter interval against the five-strip SMLib sample.
 */
void FractionalLid() {
    auto retained = [] {
        const Point size{1.125, 3.75, 2.375};
        const auto  prototype = Box(size);
        Parts       parts;
        std::size_t top = 6;
        for (std::size_t i = 0; i < 6; ++i) {
            if (prototype.Shell().faces_[i].plane_.origin_.z == size.z) {
                top = i;
            } else {
                parts.push_back(Select(Box(size), i));
            }
        }
        Require(top < 6);
        const double width = size.x / 5.;
        for (unsigned i = 0; i < 5; ++i) {
            parts.push_back(Select(Box({width, size.y, size.z}, {i * width, 0., 0.}), top));
        }
        auto joined = Kernel::Stitch(parts);
        Require(bool(joined));
        Verify(*joined, size.x * size.y * size.z, 10);
        const auto  owner    = joined->ClosedBody().value();
        const auto& body     = owner.Native();
        const auto& shell    = body.Shell();
        const auto  saved    = owner.Export();
        const auto  restored = Kernel::Import(saved);
        Require(bool(restored));
        BodyHistory history(2);
        Require(
            history.Commit(prototype) && history.Commit(body) && history.Undo() && history.Redo());
        const Point expected{0.5625000000000001, 0., size.z};
        std::size_t selected = shell.edges_.size();
        for (std::size_t i = 0; i < shell.edges_.size(); ++i) {
            const auto mid = shell.EdgePoint(i, .5);
            Require(mid && body.EdgeCurve(i)->Point(.5) == mid);
            Require(restored->body_.Native().Shell().EdgePoint(restored->edges_[i], .5) == mid);
            Require(history.Current().Shell().EdgePoint(i, .5) == mid);
            if (mid == expected) {
                Require(selected == shell.edges_.size());
                selected = i;
            }
        }
        Require(selected < shell.edges_.size());
        glm::dmat4 shift(1.);
        shift[3].y       = 1.;
        const auto moved = owner.Moved(shift);
        Require(moved && Kernel::Import(moved->Export()));
        shift[0].x          = -1.;
        const auto mirrored = owner.Transformed(shift);
        Require(mirrored && Kernel::Import(mirrored->Export()));
        return body.EdgeCurve(selected).value();
    }();
    Require(retained.Point(.5) == Point{0.5625000000000001, 0., 2.375});
}

/**
 * @brief Checks both the primary ray and the first-edge retry against original local zones.
 */
void ExteriorRays() {
    const Point        size{4.25, .8125, 9.6171875};
    constexpr double   gap    = .0003127073632900078;
    constexpr unsigned strips = 6;
    for (unsigned mask : {0u, 8u, 11983817u}) {
        Parts parts;
        for (unsigned i = 0; i < strips + 5; ++i) {
            const auto side = std::min(i, 5u);
            const auto axis = side / 2;
            Point      origin{}, extent = size;
            if (i >= 5) {
                extent.x /= strips;
                origin = {extent.x * (i - 5), 0., gap};
            }
            const auto   body  = Box(extent, origin);
            const double level = origin[axis] + (side % 2 ? extent[axis] : 0.);
            for (std::size_t f = 0; f < 6; ++f) {
                const auto& plane = body.Shell().faces_[f].plane_;
                if (plane.origin_[axis] != level || plane.du_[axis] != 0. ||
                    plane.dv_[axis] != 0.) {
                    continue;
                }
                auto sheet = Select(body, f);
                if ((mask >> i) & 1u) {
                    sheet = Kernel::ReverseFaces(sheet).value();
                }
                parts.push_back(std::move(sheet));
            }
            Require(parts.size() == i + 1);
        }
        const auto joined = Kernel::Stitch(parts);
        Require(bool(joined));
        const auto  owner = joined->ClosedBody().value();
        const auto& body  = owner.Native();
        const auto& shell = body.Shell();
        Verify(*joined, body.Volume(), 5 + strips);
        const auto restored = Kernel::Import(owner.Export());
        Require(bool(restored));
        BodyHistory history(2);
        Require(
            history.Commit(Box(size)) && history.Commit(body) && history.Undo() && history.Redo());
        const auto  radius = 2. * ((size.z + gap) - size.z);
        std::size_t raised = 0;
        bool        found  = false;
        for (std::size_t i = 0; i < shell.edges_.size(); ++i) {
            const auto mid  = shell.EdgePoint(i, .5).value();
            const auto zone = body.EdgeTolerance(i).value();
            Require(zone == ZoneTolerance() || zone == radius);
            raised += zone == radius;
            Require(restored->body_.Native().EdgeTolerance(restored->edges_[i]) == zone);
            Require(history.Current().EdgeTolerance(i) == zone);
            if (mid == Point{0., size.y * .5, size.z}) {
                Require(zone == (mask ? radius : ZoneTolerance()));
                found = true;
            }
        }
        Require(found && raised == (mask ? 5u : 2u));
    }
}

/**
 * @brief Refuses duplicate coverage, disconnected solids, point contact and curved owners.
 */
void Refusals() {
    Parts parts;
    for (unsigned f = 0; f < 6; ++f) {
        parts.push_back(Select(Box({1, 1, 1}), f));
    }
    const auto first = Kernel::Stitch(parts);
    Require(bool(first));
    for (double x : {0., .5, 1., 2.}) {
        auto more = parts;
        for (unsigned f = 0; f < 6; ++f) {
            more.push_back(Select(Box({1, 1, 1}, {x, x, x}), f));
        }
        Require(!Kernel::Stitch(more));
    }
    Parts curved;
    for (unsigned i = 0; i < 4; ++i) {
        curved.push_back(Select(Cylinder(2., 3.), i));
    }
    Require(!Kernel::Stitch(curved));
    Verify(*first, 1., 6);
}
}

/**
 * @brief Exercises both source-independent joins and invalid boundaries.
 * @return Zero after all invariants pass.
 */
int main() {
    std::mt19937 random(427);
    Permute([] { return Box({4, 7, 11}, {-1, 20, -8}); }, random);
    Region section;
    section.outer_ = {
        { 0, 0},
        {10, 0},
        {10, 7},
        { 8, 7},
        { 8, 9},
        { 0, 9}
    };
    section.holes_ = {
        {{1, 1}, {1, 3}, {3, 3}, {3, 1}},
        {{5, 1}, {5, 3}, {7, 3}, {7, 1}}
    };
    section.frame_ = {
        {-7,  3, 4},
        {.6, .8, 0},
        { 0,  0, 1}
    };
    Permute([&] { return Extrude(section, 4.); }, random);
    Roof();
    Gaps();
    FractionalLid();
    ExteriorRays();
    Refusals();
    std::cout << "256 independent planar assemblies, split roof, fractional lid, exterior rays, 12 "
                 "offset lids, "
                 "refusals and "
                 "history passed\n";
}
