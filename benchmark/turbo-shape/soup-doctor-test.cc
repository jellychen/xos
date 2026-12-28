/**
 * @file soup-doctor-test.cc
 * @brief Tests local polygon repairs, attribute identity, clearance, volume and rollback.
 */

#include <base/parallel/parallel.h>
#include <soup/doctor/doctor.h>
#include <soup/doctor/repair.h>
#include <soup/doctor/triangle-repair.h>
#include <soup/tess/triangulator.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <iomanip>
#include <iostream>
#include <limits>
#include <numbers>
#include <numeric>
#include <random>
#include <stdexcept>
#include <string>
#include <string_view>

namespace {

using namespace XOS::TS;
using namespace XOS::TS::SoupDoctor;
using Ring = std::vector<uint32_t>;

/**
 * @brief Makes test failures visible in release configurations.
 * @param valid Required postcondition.
 * @param message Invariant being tested.
 * @throws std::runtime_error When a postcondition is violated.
 */
void Require(bool valid, const char* message) {
    if (!valid) {
        throw std::runtime_error(message);
    }
}

/**
 * @brief Builds mixed polygons including deliberately conflicting occurrences.
 */
struct Model {
    /**
     * @brief Test coordinates including intentional coincident vertices.
     */
    std::vector<glm::vec3> points_;

    /**
     * @brief Original face rings in test order.
     */
    std::vector<Ring> faces_;

    /**
     * @brief Adds a unit prism with a square or concave L-shaped base.
     * @param origin Lower corner.
     * @param concave Use six-sided caps.
     * @param weld Reuse previous vertex numbers for exact shared positions.
     */
    void Prism(glm::vec3 origin = {}, bool concave = false, bool weld = false) {
        const std::vector<glm::vec2> shape=concave?
            std::vector<glm::vec2>{{0,0},{2,0},{2,1},{1,1},{1,2},{0,2}}:
            std::vector<glm::vec2>{{0,0},{1,0},{1,1},{0,1}};
        Ring lower, upper;
        for (auto z : {0, 1}) {
            for (auto p : shape) {
                const auto v  = origin + glm::vec3(p, z);
                auto       it = weld ? std::find(points_.begin(), points_.end(), v) : points_.end();
                (z ? upper : lower).push_back(it - points_.begin());
                if (it == points_.end()) {
                    points_.push_back(v);
                }
            }
        }
        faces_.emplace_back(lower.rbegin(), lower.rend());
        for (size_t i = 0; i < lower.size(); ++i) {
            const auto j = (i + 1) % lower.size();
            faces_.push_back({lower[i], lower[j], upper[j], upper[i]});
        }
        faces_.push_back(upper);
    }

    /**
     * @brief Builds discontinuous corner UVs that encode the owning face and vertex.
     * @param padding Number of unused index slots to leave after each polygon.
     * @return Independent Soup with both vertex and corner attributes.
     */
    Soup Pack(uint32_t padding = 0) const {
        size_t total = 0;
        for (const auto& ring : faces_) {
            total += ring.size();
        }
        const auto n = points_.size(), m = faces_.size();
        Soup       soup(n, 0, n, n, 0, total + padding * m, padding ? m : 0, m, total);
        for (size_t i = 0; i < n; ++i) {
            soup.Vertices()[i]      = points_[i];
            soup.VerticesColor()[i] = points_[i];
            soup.VerticesUv()[i]    = {points_[i].x, points_[i].y};
        }
        size_t offset = 0, slot = 0;
        for (size_t f = 0; f < m; ++f) {
            if (padding) {
                soup.FacesVerticesStart()[f] = offset;
            }
            soup.FacesVerticesCount()[f] = faces_[f].size();
            for (auto v : faces_[f]) {
                soup.FacesIndices()[offset++]  = v;
                soup.FacesVerticesUv()[slot++] = {float(v), float(f)};
            }
            offset += padding;
        }
        return soup;
    }
};

/**
 * @brief Checks oriented volume using the independent checked triangle stream.
 * @param soup Published geometry.
 * @return Signed volume in cubic model units.
 */
double Volume(const Soup& soup) {
    SoupTrianglesIndicesContainer tri;
    Require(
        SoupTriangulator::PerformReadOnly(&soup, &tri, false, TriangulationMode::CHECKED),
        "triangles");
    double     volume = 0.;
    const auto p = [&](size_t i) { return glm::dvec3(soup.Vertices()[tri.Indices().Data()[i]]); };
    for (size_t i = 0; i < tri.Indices().Count(); i += 3) {
        volume += glm::dot(p(i), glm::cross(p(i + 1), p(i + 2)));
    }
    return volume / 6.;
}

/**
 * @brief Checks final topology and geometry independently of the repair status.
 * @param soup In-place candidate.
 * @param expected Analytic solid volume.
 * @param options Optional limits.
 * @return Verified publication report.
 */
Report Verify(Soup& soup, double expected, const Options& options = {}) {
    Report report;
    if (!Repair(soup, options, &report)) {
        std::cerr << "failure=" << int(report.repair_error_) << " original=" << soup.FacesCount()
                  << " groups=" << report.intersections_.size()
                  << " open=" << report.open_edges_.size()
                  << " pinches=" << report.non_manifold_vertices_.size()
                  << " limited=" << report.preservation_failed_ << '\n';
        throw std::runtime_error("repair");
    }
    Require(
        report.IsClean() && IsWatertight(soup) && soup.IsManifoldSurface(true) &&
            CheckSelfIntersections(soup) == IntersectionStatus::CLEAR,
        "publication");
    Require(std::abs(Volume(soup) - expected) < 1.e-5, "volume");
    const auto p = soup.Vertices().View();
    for (size_t i = 0; i < p.size(); ++i) {
        for (size_t j = 0; j < i; ++j) {
            Require(p[i] != p[j], "coincident output vertices");
        }
    }
    return report;
}

/**
 * @brief Requires rollback including buffer identity and texture samples.
 * @param soup Damaged source.
 * @param options Policy requiring rejection.
 * @return Report referring to the unchanged source.
 */
Report Reject(Soup& soup, const Options& options = {}) {
    const auto* points  = soup.Vertices().Data();
    const auto* indices = soup.FacesIndices().Data();
    const auto  before  = soup;
    Report      report;
    Require(
        !Repair(soup, options, &report) && report.repair_error_ != RepairError::NONE,
        "unsafe acceptance");
    Require(
        points == soup.Vertices().Data() && indices == soup.FacesIndices().Data() &&
            std::ranges::equal(before.FacesIndices().View(), soup.FacesIndices().View()) &&
            std::ranges::equal(before.FacesVerticesUv().View(), soup.FacesVerticesUv().View()) &&
            std::ranges::equal(before.Vertices().View(), soup.Vertices().View()),
        "rollback");
    return report;
}

/**
 * @brief Keeps a concave six-sided polygon intact, repairs orientation and caps one opening.
 */
void Polygons() {
    Model model;
    model.Prism({}, true);
    auto        clean    = model.Pack();
    const auto* original = clean.Vertices().Data();
    Require(
        Verify(clean, 3).retained_faces_ == 8 && original == clean.Vertices().Data(), "clean copy");
    model.faces_.pop_back();
    auto       hole   = model.Pack(2);
    const auto before = Inspect(hole);
    Require(
        before.manifold_ && !before.watertight_ && before.open_edges_.size() == 6,
        "concave opening");
    Options policy;
    policy.max_hole_edges_ = 5;
    Reject(hole, policy);
    policy.max_hole_edges_ = 6;
    policy.max_deviation_  = .01;
    Require(Reject(hole, policy).preservation_failed_, "hole interior is unsampled");
    policy.max_deviation_     = 1.;
    policy.max_changed_faces_ = 0;
    const std::array<uint32_t, 2> locked{0, 1};
    policy.protected_faces_ = locked;
    Require(
        Verify(hole, 3, policy).retained_faces_ == 7 && hole.FacesVerticesCount()[0] == 6 &&
            hole.FacesVerticesCount()[7] == 6,
        "intact n-gon");
    std::reverse(model.faces_[1].begin(), model.faces_[1].end());
    auto reversed = model.Pack(1);
    Require(!Inspect(reversed).inconsistent_edges_.empty(), "winding");
    const auto refused = Reject(reversed, policy);
    Require(
        refused.preservation_failed_ && refused.repair_error_ == RepairError::PRESERVATION &&
            refused.details_.rejected_faces_ == Ring{1} && !refused.details_.committed_,
        "protected face");
    const auto edit = Verify(reversed, 3);
    Require(edit.changed_faces_ == Ring{1}, "local orientation");
    for (size_t i = 0; i < 30; ++i) {
        Require(reversed.FacesVerticesUv()[i].x == reversed.FacesIndices()[i], "corner seam");
    }
}

/**
 * @brief Tests exact comparisons under equal coordinate words and cyclic key collisions.
 */
void ExactMatches() {
    Model model;
    model.Prism();
    model.points_.push_back({-0.f, 0.f, 0.f});
    model.points_.push_back({0.f, -0.f, 0.f});
    model.points_.push_back({1.f, 0.f, -0.f});
    model.points_.push_back({std::nextafter(1.f, 2.f), 0.f, 0.f});
    const auto report = Inspect(model.Pack(2));
    Require(report.coincident_vertices_ == Ring{0, 1, 8, 9, 10}, "exact position groups");

    /*
     * Every cycle below has the very same vertex set. Only the third
     * rotates the first cycle and the fourth reverses the second.
     */
    model.faces_ = {
        {0, 1, 2, 3},
        {0, 2, 1, 3},
        {2, 3, 0, 1},
        {3, 1, 2, 0}
    };
    const auto crossed = Inspect(model.Pack(2));
    Require(crossed.duplicate_faces_ == Ring{2, 3}, "cyclic identity under equal ring keys");
}

/**
 * @brief Covers conflicting edges, pinched vertices, redundant rings and split shells.
 */
void Singularities() {
    Model model;
    model.Prism();
    model.faces_.push_back({2, 1, 0, 3});
    model.faces_.push_back({2, 2, 1});
    model.points_.push_back({9, 9, 9});
    auto       damaged = model.Pack();
    const auto scan    = Inspect(damaged);
    Require(
        scan.duplicate_faces_ == Ring{6} && scan.degenerate_faces_ == Ring{7} &&
            scan.isolated_vertices_ == Ring{8},
        "redundant rings");
    Require(Verify(damaged, 1).retained_faces_ == 6, "duplicate cleanup");
    for (auto z : {0, 1}) {
        for (bool weld : {false, true}) {
            Model pair;
            pair.Prism();
            pair.Prism({1, 1, z}, false, weld);
            auto       soup   = pair.Pack();
            const auto before = Inspect(soup);
            Require(
                weld ? !before.non_manifold_vertices_.empty()
                     : !before.coincident_vertices_.empty(),
                "pinched vertex");
            Require(!weld || z || !before.non_manifold_edges_.empty(), "shared edge");
            Options options;
            options.contact_clearance_ = 0.;
            Reject(soup, options);
            options.contact_clearance_ = 1.e-6;
            options.max_deviation_     = 1.e-6;
            const auto after           = Verify(soup, 2., options);
            Require(after.retained_faces_ >= 4 && soup.FacesCount() == 12, "local fan changes");
        }
    }
}

/**
 * @brief Checks raw edge multiplicity and directed boundary order independently of repair.
 */
void EdgeQueries() {
    /*
     * Three incident polygons share the edge 0--1, including one duplicate polygon.
     * The duplicate's other two sides occur twice and must not be called open.
     */
    Model fan;
    fan.points_ = {
        {0, 0, 0},
        {1, 0, 0},
        {0, 1, 0},
        {0, 0, 1}
    };
    fan.faces_ = {
        {0, 1, 2},
        {1, 0, 3},
        {0, 1, 2}
    };
    auto                    source  = fan.Pack(2);
    const auto*             indices = source.FacesIndices().Data();
    std::vector<Edge>       nonManifold, open, single;
    const std::vector<Edge> expectedRadial{
        {0, 1}
    };
    const std::vector<Edge> expectedOpen{
        {0, 3},
        {3, 1}
    };
    Require(
        FindEdgeDefects(source, nonManifold, open) && nonManifold == expectedRadial &&
            open == expectedOpen,
        "source incidence");
    Require(FindNonManifoldEdges(source, single) && single == nonManifold, "radial query");
    Require(FindOpenEdges(source, single) && single == open, "boundary winding");
    Require(indices == source.FacesIndices().Data(), "read-only queries");

    /*
     * A pinched vertex alone does not give any edge three incident polygons.
     * Reversing a face changes winding consistency but not raw edge incidence.
     */
    Model pinch;
    pinch.Prism();
    pinch.Prism({1, 1, 1}, false, true);
    const auto touching = pinch.Pack();
    Require(
        !IsManifold(touching) && FindEdgeDefects(touching, nonManifold, open) &&
            nonManifold.empty() && open.empty(),
        "vertex-only pinch");
    Model body;
    body.Prism({}, true);
    std::ranges::reverse(body.faces_.front());
    const auto flipped = body.Pack();
    Require(
        FindEdgeDefects(flipped, nonManifold, open) && nonManifold.empty() && open.empty() &&
            Inspect(flipped).inconsistent_edges_.size() == 6,
        "winding is independent");
    body.faces_.pop_back();
    const auto missing = body.Pack(3);
    Require(
        FindOpenEdges(missing, open) && open.size() == 6 && open == Inspect(missing).open_edges_,
        "padded hexagon");

    /*
     * Invalid input must clear a selection from a preceding successful query.
     */
    source.FacesIndices()[0] = UINT32_MAX;
    Require(
        !FindEdgeDefects(source, single, open) && single.empty() && open.empty(),
        "invalid endpoint");
    source.FacesIndices()[0] = 2;
    Require(!FindNonManifoldEdges(source, single) && single.empty(), "pinched ring");
    Require(!FindEdgeDefects(missing, single, single), "aliased selections");
    Require(!FindOpenEdges(Soup{}, open) && open.empty(), "missing layout");
}

/**
 * @brief Verifies face provenance and partial diagnostics when regions share a large polygon.
 */
void FaceQueries() {
    /*
     * Two independent vertical quads cut the same horizontal polygon. A distant
     * unrelated face gives a nonzero source offset for all confirmed hits.
     */
    Model cuts;
    cuts.points_ = {
        {20,  0,  0},
        {21,  0,  0},
        {20,  1,  0},
        {-4, -2,  0},
        { 4, -2,  0},
        { 4,  2,  0},
        {-4,  2,  0},
        {-2, -1, -1},
        {-2,  1, -1},
        {-2,  1,  1},
        {-2, -1,  1},
        { 2, -1, -1},
        { 2,  1, -1},
        { 2,  1,  1},
        { 2, -1,  1}
    };
    cuts.faces_ = {
        {0, 1, 2},
        {3, 4, 5, 6},
        {7, 8, 9, 10},
        {11, 12, 13, 14}
    };
    const auto                     input = cuts.Pack(2);
    std::vector<IntersectionGroup> groups;
    Ring                           faces{99};
    const std::vector<Edge>        left{
               {1, 2}
    },
        right{{1, 3}};
    Require(
        FindSelfIntersections(input, groups) == IntersectionStatus::INTERSECTING &&
            groups.size() == 2 && groups[0].pairs_ == left && groups[1].pairs_ == right,
        "separate punctures");
    Require(
        FindSelfIntersectingFaces(input, faces) == IntersectionStatus::INTERSECTING &&
            faces == Ring{1, 2, 3},
        "unique source faces");

    cuts.faces_.insert(cuts.faces_.begin(), Ring{0, 1});
    Require(
        FindSelfIntersectingFaces(cuts.Pack(), faces) == IntersectionStatus::INCOMPLETE &&
            faces == Ring{2, 3, 4},
        "confirmed partial results");
    auto invalid              = cuts.Pack();
    invalid.FacesIndices()[0] = UINT32_MAX;
    Require(
        FindSelfIntersectingFaces(invalid, faces) == IntersectionStatus::INCOMPLETE &&
            faces.empty(),
        "invalid contact layout");

    /*
     * A self-crossing ring is a confirmed hit even when there is no complete
     * decomposition. A coplanar overlap between two simple faces is fully testable.
     */
    Model bow;
    bow.points_ = {
        {0, 0, 0},
        {1, 1, 0},
        {0, 1, 0},
        {1, 0, 0}
    };
    bow.faces_ = {
        {0, 1, 2, 3}
    };
    Require(
        FindSelfIntersectingFaces(bow.Pack(), faces) == IntersectionStatus::INCOMPLETE &&
            faces == Ring{0},
        "crossed contour");

    Model overlap;
    overlap.points_ = {
        {0, 0, 0},
        {3, 0, 0},
        {0, 3, 0},
        {1, 1, 0},
        {3, 1, 0},
        {1, 3, 0}
    };
    overlap.faces_ = {
        {0, 1, 2},
        {3, 4, 5}
    };
    Require(
        FindSelfIntersectingFaces(overlap.Pack(), faces) == IntersectionStatus::INTERSECTING &&
            faces == Ring{0, 1},
        "coplanar overlap");

    Model clean;
    clean.Prism();
    Require(
        FindSelfIntersections(clean.Pack(), groups) == IntersectionStatus::CLEAR && groups.empty(),
        "clear groups");
    Require(
        FindSelfIntersectingFaces(clean.Pack(), faces) == IntersectionStatus::CLEAR &&
            faces.empty(),
        "clear selection");
}

/**
 * @brief Checks exact face ids and contact pairs against translated unit cubes.
 * @details Positive shifts below one cross the three upper planes of the first
 * cube and the three lower planes of the second. A gap on X removes every hit.
 */
void AnalyticContacts() {
    /*
     * The model numbers each prism bottom, four sides in order, then top.
     * Only planes with different normals can meet in the open translation range.
     */
    const Ring              expected{2, 3, 5, 6, 7, 10};
    const std::vector<Edge> pairs{
        {2,  6},
        {2,  7},
        {3,  6},
        {3, 10},
        {5,  7},
        {5, 10}
    };
    std::mt19937                   random(435728);
    const auto                     shift = [&]() { return float(1 + random() % 4095) / 4096.f; };
    Ring                           faces;
    std::vector<IntersectionGroup> groups;
    for (size_t seed = 0; seed < 10000; ++seed) {
        /*
         * Use exactly representable binary fractions. Repeat each translation
         * with a full unit offset on X, reusing the previous output selections.
         */
        const glm::vec3 offset{shift(), shift(), shift()};
        for (int gap : {0, 1}) {
            Model boxes;
            boxes.Prism();
            boxes.Prism(offset + glm::vec3(gap, 0, 0));
            const auto input  = boxes.Pack(seed % 3);
            const auto status = FindSelfIntersectingFaces(input, faces);
            Require(FindSelfIntersections(input, groups) == status, "contact status mismatch");
            if (gap) {
                Require(
                    status == IntersectionStatus::CLEAR && faces.empty() && groups.empty(),
                    "false intersection across a gap");
            } else {
                Require(
                    status == IntersectionStatus::INTERSECTING && faces == expected &&
                        groups.size() == 1 && groups.front().faces_ == expected &&
                        groups.front().pairs_ == pairs,
                    "incorrect analytic intersections");
            }
        }
    }
}

/**
 * @brief Exercises independent scratch lifetimes across repeated jobs and both strategies.
 */
void ArenaChecks() {
    /*
     * A job owns its working meshes. Its published buffers must survive subsequent
     * allocations and remain readable by the waiting thread after the task exits.
     */
    std::array<Soup, 8>   outputs;
    std::array<Report, 8> reports;
    Base::TaskGroup       workers;
    for (size_t job = 0; job < outputs.size(); ++job) {
        workers.Run([&, job] {
            Model islands;
            for (int block = 0; block < 24; ++block) {
                islands.Prism({3 * block, 0, 0});
                islands.faces_.pop_back();
            }
            Pipeline pipeline;
            pipeline.strategy_ = job % 2 ? RepairStrategy::TRIANGLES : RepairStrategy::POLYGONS;
            outputs[job]       = islands.Pack();
            Require(pipeline.Run(outputs[job], {}, &reports[job]), "worker publication");
            for (size_t iteration = 0; iteration < 8; ++iteration) {
                FaceQueries();
                EdgeQueries();
                Require(Inspect(outputs[job]).IsClean(), "scratch reuse");
            }
        });
    }
    workers.Wait();
    for (size_t job = 0; job < outputs.size(); ++job) {
        Require(
            reports[job].IsClean() && reports[job].details_.cap_sizes_.size() == 24 &&
                Inspect(outputs[job]).IsClean() && std::abs(Volume(outputs[job]) - 24.) < 1.e-5,
            "expired scratch storage");
    }
}

/**
 * @brief Verifies disjoint contact groups, exterior volume and an untouched third shell.
 */
void Intersections() {
    Model model;
    model.Prism();
    model.Prism({.5, .5, .5});
    model.Prism({5, 0, 0}, true);
    auto soup = model.Pack();
    Require(
        IsWatertight(soup) && CheckSelfIntersections(soup) == IntersectionStatus::INTERSECTING,
        "intersecting closed shells");
    Options                       options;
    const std::array<uint32_t, 2> locked{12, 19};
    options.protected_faces_   = locked;
    options.max_changed_faces_ = 0;
    Require(Reject(soup, options).preservation_failed_, "edit count");
    options.max_changed_faces_ = 12;
    const auto report          = Verify(soup, 4.875, options);
    Require(
        report.retained_faces_ >= 8 && soup.FacesVerticesCount()[12] == 6 &&
            soup.FacesVerticesCount()[19] == 6,
        "protected island");
    for (size_t i = 0; i < soup.VerticesCount(); ++i) {
        Require(
            glm::distance(soup.Vertices()[i], soup.VerticesColor()[i]) < 1.e-5f,
            "cut interpolation");
    }
    model.Prism({10, 0, 0});
    model.Prism({10.5, .5, .5});
    soup = model.Pack();
    std::vector<IntersectionGroup> groups;
    Require(
        FindSelfIntersections(soup, groups) == IntersectionStatus::INTERSECTING &&
            groups.size() == 2 && groups[1].faces_.front() >= 20,
        "group numbering");
    Verify(soup, 6.75);
}

/**
 * @brief Verifies all stage switches, unmet prerequisites and rollback on disabled repairs.
 */
void PipelineChecks() {
    Model combined;
    combined.Prism();
    combined.Prism({.5, .5, .5});
    combined.faces_.pop_back();
    combined.faces_.push_back(combined.faces_.front());
    for (unsigned mask = 0; mask < 8; ++mask) {
        Pipeline policy;
        policy.repair_manifold_           = mask & 1;
        policy.repair_watertight_         = mask & 2;
        policy.repair_self_intersections_ = mask & 4;
        auto        soup                  = combined.Pack();
        const auto* buffer                = soup.FacesIndices().Data();
        Report      result;
        const bool  accepted = policy.Run(soup, {}, &result);
        const auto& details  = result.details_;
        Require(accepted == (mask == 7) && accepted == details.committed_, "pipeline switches");
        Require(details.triangulation_.status_ == StageStatus::DISABLED, "unexpected conversion");
        if (!accepted) {
            const auto error = !(mask & 1)   ? RepairError::TOPOLOGY
                               : !(mask & 2) ? RepairError::BOUNDARY
                                             : RepairError::INTERSECTION;
            Require(
                result.repair_error_ == error && soup.FacesIndices().Data() == buffer &&
                    details.validation_.status_ == StageStatus::NOT_REACHED,
                "stage order");
        } else {
            Require(
                result.IsClean() && details.removed_faces_ == 1 && details.cap_sizes_ == Ring{4} &&
                    details.boundary_edges_ == 4 && details.reconstructed_exterior_ &&
                    details.contact_pairs_ > 0 && std::abs(Volume(soup) - 1.875) < 1.e-6,
                "pipeline summary");
        }

        Model clean;
        clean.Prism();
        auto        untouched = clean.Pack();
        const auto* points    = untouched.Vertices().Data();
        Require(
            policy.Run(untouched, {}, &result) && result.IsClean() && !result.details_.committed_ &&
                points == untouched.Vertices().Data(),
            "disabled no-op");
    }
}

/**
 * @brief Checks that the two routes share no implicit fallback or projected output coordinates.
 */
void WarpedFaces() {
    Model model;
    model.Prism({}, true);
    model.points_[7].z += .15f;
    model.points_[9].z -= .12f;
    model.points_[1].z -= .1f;
    model.points_[3].z += .08f;
    const auto original = model.Pack();
    const auto volume   = Volume(original);
    auto       native   = original;
    Require(Verify(native, volume).retained_faces_ == 8, "warped polygon retained");

    Pipeline triangles;
    triangles.strategy_ = RepairStrategy::TRIANGLES;
    auto   mesh         = model.Pack(3);
    Report report;
    Require(
        triangles.Run(mesh, {}, &report) && report.IsClean() && mesh.FacesCount() == 20 &&
            report.details_.triangulated_faces_ == 8 && report.details_.committed_ &&
            std::abs(Volume(mesh) - volume) < 1.e-6,
        "warped conversion");
    for (auto count : mesh.FacesVerticesCount().View()) {
        Require(count == 3, "triangle-only output");
    }
    for (size_t slot = 0; slot < mesh.FacesIndices().Count(); ++slot) {
        Require(mesh.FacesVerticesUv()[slot].x == mesh.FacesIndices()[slot], "triangle corner UV");
    }

    model.faces_.pop_back();
    auto       open   = model.Pack();
    const auto repair = Verify(open, volume);
    Require(
        repair.retained_faces_ == 7 && open.FacesVerticesCount()[7] == 6 &&
            std::ranges::equal(open.Vertices().View(), original.Vertices().View()),
        "warped rim");

    Model box;
    box.Prism();
    box.faces_.pop_back();
    auto cap = box.Pack();
    Require(
        triangles.Run(cap, {}, &report) && report.IsClean() && cap.FacesCount() == 12 &&
            std::abs(Volume(cap) - 1) < 1.e-6 && report.details_.cap_sizes_ == Ring{4},
        "triangle cap");

    Model islands;
    islands.Prism();
    islands.Prism({3, 0, 0});
    auto both = islands.Pack();
    Require(triangles.Run(both, {}, &report) && both.FacesCount() == 24, "component preservation");
    triangles.keep_largest_component_ = true;
    Options strict;
    strict.max_deviation_ = .01;
    auto single           = islands.Pack();
    Require(
        !triangles.Run(single, strict, &report) && report.preservation_failed_ &&
            single.FacesCount() == 12,
        "component budget");
    Require(
        triangles.Run(single, {}, &report) && report.details_.discarded_components_ == 1 &&
            std::abs(Volume(single) - 1) < 1.e-6,
        "largest component");
}

/**
 * @brief Exercises a warped octagonal inlay that shares an entire ear with a pentagon.
 */
void SharedEar() {
    Model model;
    model.Prism();
    model.faces_.pop_back();
    for (auto& point : model.points_) {
        point.x *= .08f;
        point.y *= .16f;
    }
    model.points_[6].z        = .95f;
    constexpr auto eighthTurn = std::numbers::pi / 4.;
    for (int i = 0; i < 8; ++i) {
        const auto angle = (i - 3) * eighthTurn;
        const auto x     = .5 + .41 * std::cos(angle);
        const auto y     = .5 + .41 * std::sin(angle);
        const auto z     = 1. - .05 * x * y + .026 * (1. + .27 * std::cos(2 * i * eighthTurn));
        model.points_.emplace_back(.08 * x, .16 * y, z);
    }
    for (uint32_t i = 0; i < 4; ++i) {
        const auto next = (i + 1) % 4;
        model.faces_.push_back({4 + i, 4 + next, 8 + 2 * next, 9 + 2 * i, 8 + 2 * i});
    }
    model.faces_.push_back({8, 9, 10, 11, 12, 13, 14, 15});

    const auto original = model.Pack(2);
    const auto input    = Inspect(original);
    Require(
        input.manifold_ && input.watertight_ && input.intersections_.size() == 1,
        "shared ear setup");

    // A missing parent or a stale corner range must never redirect a triangle write.
    namespace Kernel = XOS::TS::SoupDoctor::Detail;
    Kernel::PolygonMap parents;
    Kernel::Ring       owners;
    RepairDetails      details;
    Soup               stream;
    Require(Kernel::Triangulate(original, stream, owners, parents, details), "shared ear ancestry");
    const Soup         unchanged = stream;
    Kernel::PolygonMap missing;
    Require(
        !Kernel::RepairSharedEars(original, {}, missing, stream) &&
            std::ranges::equal(stream.FacesIndices().View(), unchanged.FacesIndices().View()),
        "missing ear owner changed triangle slots");
    for (size_t i = 0; i < parents.offsets_.size(); ++i) {
        parents.offsets_[i] = 3 * i;
    }
    Require(
        !Kernel::RepairSharedEars(original, {}, parents, stream) &&
            std::ranges::equal(stream.FacesIndices().View(), unchanged.FacesIndices().View()),
        "stale ear offsets changed triangle slots");

    for (auto strategy : {RepairStrategy::POLYGONS, RepairStrategy::TRIANGLES}) {
        auto     mesh = original;
        Pipeline pipeline;
        Report   report;
        pipeline.strategy_ = strategy;
        Require(
            pipeline.Run(mesh, {}, &report) && report.IsClean() &&
                report.details_.flipped_diagonals_ && !report.details_.split_vertices_ &&
                !report.details_.removed_faces_ && report.details_.cap_sizes_.empty() &&
                std::ranges::equal(original.Vertices().View(), mesh.Vertices().View()),
            "shared ear repair");
        Require(
            strategy == RepairStrategy::TRIANGLES ? mesh.FacesCount() == 28
                                                  : report.retained_faces_ == 9,
            "shared ear locality");
        for (size_t slot = 0; slot < mesh.FacesIndices().Count(); ++slot) {
            Require(mesh.FacesVerticesUv()[slot].x == mesh.FacesIndices()[slot], "shared ear UV");
        }
    }
}

/**
 * @brief Requires a missing inside corner to retain the exact L section of both end faces.
 */
void FoldedWalls() {
    Model model;
    model.Prism({}, true);
    model.faces_.erase(model.faces_.begin() + 3, model.faces_.begin() + 5);
    auto       mesh     = model.Pack(2);
    const Soup original = mesh;

    /*
     * The unmodified opening has six sides. A cap limit must apply to that
     * original loop before any inferred strips are allowed to subdivide it.
     */
    Options limits;
    limits.max_hole_edges_ = 5;
    Require(Reject(mesh, limits).repair_error_ == RepairError::BOUNDARY, "folded rim budget");
    limits.max_hole_edges_    = 6;
    limits.max_changed_faces_ = 0;
    const auto result         = Verify(mesh, 3., limits);
    Require(
        result.changed_faces_.empty() && result.details_.cap_sizes_ == Ring{4, 4} &&
            mesh.FacesCount() == 8 && mesh.VerticesCount() == original.VerticesCount() &&
            std::ranges::equal(original.Vertices().View(), mesh.Vertices().View()),
        "missing inside corner");

    /*
     * The crease is the vertical edge through (1,1). Each new strip must
     * contain its two endpoints. A diagonal shortcut would close the hole too.
     */
    for (size_t face = 6; face < 8; ++face) {
        const auto ring = mesh.FacesIndices().View().subspan(mesh.FacesVerticesStart()[face], 4);
        Require(
            std::ranges::find(ring, 3) != ring.end() && std::ranges::find(ring, 9) != ring.end(),
            "crease edge");
    }

    Pipeline pipeline;
    pipeline.strategy_ = RepairStrategy::TRIANGLES;
    auto   triangles   = original;
    Report report;
    Require(
        pipeline.Run(triangles, {}, &report) && report.IsClean() && triangles.FacesCount() == 20 &&
            std::abs(Volume(triangles) - 3.) < 1.e-7 &&
            std::ranges::equal(original.Vertices().View(), triangles.Vertices().View()),
        "triangular inside corner");
}

/**
 * @brief Keeps correct topology and discontinuous UVs when conforming a single coarse edge.
 */
void LocalRepairs() {
    /*
     * An unrelated concave prism follows the cracked box in the same padded
     * index stream. The only required edit is one extra corner on its bottom.
     */
    Model model;
    model.Prism();
    model.Prism({3, 0, 0}, true);
    const auto midpoint = uint32_t(model.points_.size());
    model.points_.push_back({.5f, 0, 0});
    model.faces_[1].insert(model.faces_[1].begin() + 1, midpoint);
    auto       mesh     = model.Pack(3);
    const Soup original = mesh;

    /*
     * Disabling closure or locking the only editable face must leave both
     * shells untouched. Allow exactly one replacement for the successful run.
     */
    Pipeline policy;
    policy.repair_watertight_ = false;
    Report rejected;
    Require(
        !policy.Run(mesh, {}, &rejected) && rejected.repair_error_ == RepairError::BOUNDARY,
        "disabled seam closure");
    Options                       options;
    const std::array<uint32_t, 1> locked{0};
    options.protected_faces_ = locked;
    Require(Reject(mesh, options).preservation_failed_, "protected coarse edge");

    const std::array<uint32_t, 4> protectedFaces{1, 2, 6, 13};
    options.protected_faces_   = protectedFaces;
    options.max_changed_faces_ = 1;
    const auto report          = Verify(mesh, 4., options);
    Require(
        report.changed_faces_ == Ring{0} && report.details_.conformed_edges_ == 1 &&
            report.details_.cap_sizes_.empty() && mesh.FacesCount() == original.FacesCount() &&
            mesh.FacesVerticesCount()[0] == 5 &&
            std::ranges::equal(mesh.Vertices().View(), original.Vertices().View()),
        "local edge subdivision");

    /*
     * The inserted corner inherits the coarse face's chart, independently
     * of the UV at the opposite side of the same geometric seam.
     */
    const auto bottom = mesh.FacesIndices().View().first(5);
    const auto slot   = std::ranges::find(bottom, midpoint) - bottom.begin();
    Require(slot < 5 && mesh.FacesVerticesUv()[slot] == glm::vec2(.5f, 0), "interpolated seam UV");
    size_t oldChart = 4, newChart = 5;
    for (uint32_t face = 1; face < original.FacesCount(); ++face) {
        const auto count  = original.FacesVerticesCount()[face];
        const auto before = original.FacesVerticesStart()[face];
        const auto after  = mesh.FacesVerticesStart()[face];
        Require(
            mesh.FacesVerticesCount()[face] == count &&
                std::ranges::equal(
                    mesh.FacesIndices().View().subspan(after, count),
                    original.FacesIndices().View().subspan(before, count)) &&
                std::ranges::equal(
                    mesh.FacesVerticesUv().View().subspan(newChart, count),
                    original.FacesVerticesUv().View().subspan(oldChart, count)),
            "unaffected ring or chart changed");
        oldChart += count;
        newChart += count;
    }

    /*
     * Reject a genuine far-away sliver, but remove a vanishing fin backed by
     * two original faces. The attachment point itself must not survive as debris.
     */
    Model fin;
    fin.Prism();
    fin.points_.push_back({.5f, 0, 1.e-10f});
    fin.faces_.push_back({0, 1, 8});
    auto attached = fin.Pack();
    Require(
        Verify(attached, 1.).changed_faces_ == Ring{6} && attached.VerticesCount() == 8 &&
            attached.FacesCount() == 6,
        "attached fin");

    /*
     * The full two-sided partition disappears even with additional copies.
     * No exterior polygons may be combined across the original seam.
     */
    Model stack;
    stack.Prism({}, true);
    stack.Prism({0, 0, 1}, true, true);
    stack.faces_.push_back(stack.faces_[7]);
    auto joined = stack.Pack();
    Require(
        Verify(joined, 6.).changed_faces_ == Ring{7, 8, 16} && joined.FacesCount() == 14,
        "concave partition");
}

/**
 * @brief Checks self-loop diagnostics, repeated closure slots and short-edge policy.
 */
void CollapsedCorners() {
    Model model;
    model.Prism();
    model.faces_[1].insert(model.faces_[1].begin(), 0);
    model.faces_[2].push_back(model.faces_[2].front());
    auto                    source = model.Pack(2);
    const auto              report = Inspect(source);
    const std::vector<Edge> expected{
        {0, 0},
        {1, 1}
    };
    Require(report.degenerate_edges_ == expected && !report.IsClean(), "zero edges in source");

    for (auto strategy : {RepairStrategy::POLYGONS, RepairStrategy::TRIANGLES}) {
        auto     mesh = source;
        Pipeline policy;
        policy.strategy_        = strategy;
        policy.repair_manifold_ = false;
        Report result;
        Require(
            !policy.Run(mesh, {}, &result) && !result.details_.committed_ &&
                std::ranges::equal(source.FacesIndices().View(), mesh.FacesIndices().View()),
            "disabled corner cleanup");
        policy.repair_manifold_ = true;
        Require(
            policy.Run(mesh, {}, &result) && result.IsClean() && mesh.VerticesCount() == 8 &&
                std::abs(Volume(mesh) - 1.) < 1.e-6,
            "repeated corner cleanup");
    }
}

/**
 * @brief Reorders a crossed wall without moving any of its corners or losing its UV chart.
 */
void CrossedContours() {
    for (const auto strategy : {RepairStrategy::POLYGONS, RepairStrategy::TRIANGLES}) {
        Pipeline pipeline;
        pipeline.strategy_ = strategy;
        for (bool mixed : {false, true}) {
            Model model;
            model.Prism();
            std::swap(model.faces_.back()[1], model.faces_.back()[2]);
            if (mixed) {
                model.Prism({.5f, .5f, .5f});
                model.faces_.pop_back();
            }
            const auto input = model.Pack(2);
            auto       mesh  = input;
            Report     report;
            Require(
                pipeline.Run(mesh, {}, &report) && report.IsClean() &&
                    report.details_.restored_contours_ == Ring{5} &&
                    std::abs(Volume(mesh) - (mixed ? 1.875 : 1.)) < 1.e-7,
                "crossed contour");
            if (!mixed) {
                for (size_t i = 0; i < mesh.FacesIndices().Count(); ++i) {
                    Require(mesh.FacesVerticesUv()[i].x == mesh.FacesIndices()[i], "contour chart");
                }
                if (strategy == RepairStrategy::POLYGONS) {
                    Require(
                        report.changed_faces_ == Ring{5} && mesh.FacesCount() == 6,
                        "contour locality");
                }
            }

            Options                       locked;
            const std::array<uint32_t, 1> protectedFaces{5};
            locked.protected_faces_ = protectedFaces;
            mesh                    = input;
            const auto* original    = mesh.FacesIndices().Data();
            Require(
                !pipeline.Run(mesh, locked, &report) && report.preservation_failed_ &&
                    original == mesh.FacesIndices().Data(),
                "locked crossed contour");
        }
    }
}

/**
 * @brief Reconstructs a multiply crossed end ring of a closed regular prism from its side walls.
 */
void WovenLids() {
    for (uint32_t count : {8, 16, 32, 64, 128, 256}) {
        Model model;
        Ring  bottom, top;
        for (uint32_t i = 0; i < count; ++i) {
            const auto angle = 2. * std::numbers::pi * i / count;
            model.points_.emplace_back(std::cos(angle), std::sin(angle), 0);
            model.points_.emplace_back(std::cos(angle), std::sin(angle), 1);
            bottom.push_back(2 * (count - i - 1));
            top.push_back(2 * ((3 * i) % count) + 1);
            const auto j = (i + 1) % count;
            model.faces_.push_back({2 * i, 2 * j, 2 * j + 1, 2 * i + 1});
        }
        model.faces_.push_back(bottom);
        model.faces_.push_back(top);
        const auto expected = .5 * count * std::sin(2. * std::numbers::pi / count);
        for (auto strategy : {RepairStrategy::POLYGONS, RepairStrategy::TRIANGLES}) {
            auto     mesh = model.Pack(2);
            Pipeline pipeline;
            pipeline.strategy_ = strategy;
            Report report;
            Require(
                pipeline.Run(mesh, {}, &report) && report.IsClean() &&
                    report.details_.restored_contours_ == Ring{count + 1} &&
                    mesh.VerticesCount() == 2 * count && std::abs(Volume(mesh) - expected) < 1.e-6,
                "multiply crossed end ring");
        }
    }
}

/**
 * @brief Evaluates occupancy by oriented solid angle independently of the kernel ray tests.
 * @param soup Closed result with consistently oriented rings.
 * @param point Probe strictly off every face and boundary.
 * @return True when one layer of material covers the probe.
 */
bool ContainsMaterial(const Soup& soup, glm::dvec3 point) {
    double angle  = 0;
    size_t cursor = 0;
    for (auto count : soup.FacesVerticesCount().View()) {
        const auto get = [&](size_t offset) {
            const auto vertex = soup.FacesIndices()[cursor + offset];
            return glm::normalize(glm::dvec3(soup.Vertices()[vertex]) - point);
        };
        const auto a = get(0);
        for (size_t i = 2; i < count; ++i) {
            const auto b = get(i - 1), c = get(i);
            angle += 2. * std::atan2(
                              glm::dot(a, glm::cross(b, c)),
                              1. + glm::dot(a, b) + glm::dot(b, c) + glm::dot(c, a));
        }
        cursor += count;
    }
    const double turns = angle / (4 * std::numbers::pi);
    Require(std::abs(turns) < 1.e-7 || std::abs(turns - 1.) < 1.e-7, "signed material depth");
    return turns > .5;
}

/**
 * @brief Rebuilds open tubes with both signs of relief and varying sampling density.
 * @param count Number of different profiles per representation.
 */
void OpenTubes(unsigned count) {
    for (unsigned seed = 0; seed < count; ++seed) {
        /*
         * The intact reference retains the annular lip. The input omits only this lip.
         * Vary the axis, angular origin and relative height of the two boundaries.
         */
        constexpr unsigned kSides[] = {4, 5, 6, 8, 12, 16, 32, 64};
        const unsigned     n        = kSides[seed % 8];
        const double       drop     = (seed / 8 % 2 ? -1. : 1.) * (.001 + .001 * (seed / 16 % 100));
        const double       twist    = (seed / 1600) * .173;
        Model              model;
        for (unsigned layer = 0; layer < 4; ++layer) {
            const double radius = layer < 2 ? 2. : 1.;
            const double height = layer == 3 ? 2. - drop : (layer % 2 ? 2. : 0.);
            for (unsigned i = 0; i < n; ++i) {
                const double angle = twist + 2. * std::numbers::pi * i / n;
                glm::vec3    point(radius * std::cos(angle), radius * std::sin(angle), height);
                for (unsigned k = 0; k < seed % 3; ++k) {
                    point = {point.y, point.z, point.x};
                }
                model.points_.push_back(point);
            }
        }
        for (unsigned i = 0; i < n; ++i) {
            const auto j = (i + 1) % n;
            model.faces_.push_back({i, j, n + j, n + i});
            model.faces_.push_back({2 * n + j, 2 * n + i, 3 * n + i, 3 * n + j});
            model.faces_.push_back({j, i, 2 * n + i, 2 * n + j});
        }
        const auto input = model.Pack(1);
        for (unsigned i = 0; i < n; ++i) {
            const auto j = (i + 1) % n;
            model.faces_.push_back({n + i, n + j, 3 * n + j, 3 * n + i});
        }
        const auto expected = Volume(model.Pack());
        for (auto strategy : {RepairStrategy::POLYGONS, RepairStrategy::TRIANGLES}) {
            Pipeline pipeline;
            pipeline.strategy_ = strategy;
            Report report;
            auto   mesh = input;
            Require(
                pipeline.Run(mesh, {}, &report) && report.IsClean() && Inspect(mesh).IsClean(),
                "open tube validation");
            /*
             * The edge count is half the corner count on a closed oriented surface.
             * A pair of independent lids would add two to the Euler characteristic.
             */
            Require(
                2 * (mesh.VerticesCount() + mesh.FacesCount()) == mesh.FacesIndices().Count() &&
                    std::abs(Volume(mesh) - expected) < 1.e-5,
                "through bore and lip volume");
            Require(
                report.details_.bridged_rims_ == 1 && report.details_.inferred_rims_.size() == 2 &&
                    report.details_.shells_ == 1 && report.details_.euler_ == 0 &&
                    report.details_.inferred_surface_ &&
                    report.details_.inferred_faces_.size() ==
                        (strategy == RepairStrategy::POLYGONS ? n : 2 * n),
                "tube audit");
            Require(
                mesh.VerticesCount() == input.VerticesCount() &&
                    std::ranges::equal(mesh.Vertices().View(), input.Vertices().View()),
                "tube positions");
            if (strategy == RepairStrategy::POLYGONS) {
                Require(
                    report.changed_faces_.empty() && report.retained_faces_ == 3 * n &&
                        mesh.FacesCount() == 4 * n,
                    "unchanged tube walls");
                Require(
                    std::ranges::equal(
                        input.FacesVerticesUv().View(),
                        mesh.FacesVerticesUv().View().first(input.FacesVerticesUv().Count())),
                    "unchanged wall UVs");
            }
            Require(
                pipeline.Run(mesh, {}, &report) && !report.details_.committed_, "tube idempotence");
            if (!seed) {
                const glm::dvec3 clear[] = {
                    {0, 0, 1.9995},
                    {0, 0,     1.}
                };
                const glm::dvec3 solid[] = {
                    {1.5, 0, 1.}
                };
                const glm::dvec3 boundary[] = {
                    {1, 0, 1.}
                };
                Options probes;
                probes.solid_samples_ = solid;
                probes.void_samples_  = clear;
                Require(pipeline.Run(mesh, probes, &report), "verified bore and wall");
                probes.solid_samples_ = boundary;
                probes.void_samples_  = solid;
                Require(
                    !pipeline.Run(mesh, probes, &report) && report.preservation_failed_ &&
                        report.details_.failed_solid_samples_.size() == 1 &&
                        report.details_.failed_void_samples_.size() == 1,
                    "reject ambiguous probes");
                auto steep = input;
                for (unsigned i = 3 * n; i < 4 * n; ++i) {
                    steep.Vertices()[i].z = 1.2f;
                }
                const auto* original = steep.Vertices().Data();
                Require(
                    !pipeline.Run(steep, {}, &report) &&
                        report.repair_error_ == RepairError::BOUNDARY &&
                        !report.details_.committed_ && report.details_.inferred_rims_.size() == 2 &&
                        original == steep.Vertices().Data(),
                    "ambiguous distant lids");
                auto    rejected = input;
                Options design;
                design.expected_euler_ = 2;
                const auto* indices    = rejected.FacesIndices().Data();
                Require(
                    !pipeline.Run(rejected, design, &report) && report.preservation_failed_ &&
                        report.details_.euler_ == 0 && indices == rejected.FacesIndices().Data(),
                    "bore budget rollback");
                design.expected_euler_  = 0;
                design.expected_shells_ = 2;
                Require(
                    !pipeline.Run(mesh, design, &report) && report.preservation_failed_,
                    "clean shell count guard");
            }
        }
    }
}

/**
 * @brief Certifies a small measured wall beside a thousand-unit solid in either input order.
 */
void MixedScales() {
    for (bool reverse : {false, true}) {
        Model model;
        for (bool small : {reverse, !reverse}) {
            model.Prism();
            for (auto& point : std::span(model.points_).last(8)) {
                if (small) {
                    point.z *= .0001f;
                } else {
                    point = glm::vec3(100) + 1000.f * point;
                }
            }
        }
        const auto input = model.Pack();
        Require(Inspect(input).IsClean(), "separate part thresholds");
        for (auto strategy : {RepairStrategy::POLYGONS, RepairStrategy::TRIANGLES}) {
            auto     mesh = input;
            Pipeline pipeline;
            pipeline.strategy_ = strategy;
            Require(
                pipeline.Run(mesh) && mesh.VerticesCount() == 16 &&
                    std::ranges::equal(input.Vertices().View(), mesh.Vertices().View()),
                "thin part lost");
        }
        Options limits;
        limits.minimum_length_ = .0002;
        Require(Inspect(input, limits).degenerate_edges_.size() == 4, "absolute length floor");
    }
}

/**
 * @brief Reorders a crossed 509-gon only from the cyclic evidence of its side walls.
 */
void LongContour() {
    constexpr uint32_t kCount = 509;
    Model              model;
    Ring               top, bottom;
    for (uint32_t i = 0; i < kCount; ++i) {
        const double angle = 2. * std::numbers::pi * i / kCount;
        model.points_.emplace_back(std::cos(angle), std::sin(angle), 0.);
        model.points_.emplace_back(std::cos(angle), std::sin(angle), 1.);
        bottom.push_back(2 * (kCount - 1 - i));
        top.push_back(2 * ((i * 3) % kCount) + 1);
        const auto next = 2 * ((i + 1) % kCount);
        model.faces_.push_back({2 * i, next, next + 1, 2 * i + 1});
    }
    model.faces_.push_back(bottom);
    model.faces_.push_back(top);
    const auto expected = .5 * kCount * std::sin(2 * std::numbers::pi / kCount);
    for (auto strategy : {RepairStrategy::POLYGONS, RepairStrategy::TRIANGLES}) {
        Pipeline pipeline;
        pipeline.strategy_ = strategy;
        auto   mesh        = model.Pack(1);
        Report report;
        Require(
            pipeline.Run(mesh, {}, &report) &&
                report.details_.restored_contours_ == Ring{kCount + 1} && report.IsClean() &&
                std::abs(Volume(mesh) - expected) < 1.e-5,
            "long crossed contour");
        for (size_t i = 0; i < mesh.FacesIndices().Count(); ++i) {
            Require(mesh.FacesVerticesUv()[i].x == mesh.FacesIndices()[i], "long contour UV");
        }
    }
}

/**
 * @brief Fills a plate around two separate through holes with unequal boundary counts.
 */
void PerforatedPlate() {
    /*
     * A five-by-three cell grid has two one-cell bores. Generate bottom
     * quads and boundary walls, keeping the entire top patch absent.
     */
    Model model;
    for (unsigned z = 0; z <= 1; ++z) {
        for (unsigned y = 0; y <= 3; ++y) {
            for (unsigned x = 0; x <= 5; ++x) {
                model.points_.emplace_back(x, y, z);
            }
        }
    }
    const auto solid = [](int x, int y) {
        return x >= 0 && x < 5 && y >= 0 && y < 3 && (y != 1 || (x != 1 && x != 3));
    };
    for (int y = 0; y < 3; ++y) {
        for (int x = 0; x < 5; ++x) {
            if (!solid(x, y)) {
                continue;
            }
            const auto base = uint32_t(y * 6 + x);
            const Ring corners{base, base + 1, base + 7, base + 6};
            model.faces_.emplace_back(corners.rbegin(), corners.rend());
            const bool walls[] = {
                !solid(x, y - 1), !solid(x + 1, y), !solid(x, y + 1), !solid(x - 1, y)};
            for (unsigned i = 0; i < 4; ++i) {
                if (walls[i]) {
                    const auto a = corners[i], b = corners[(i + 1) % 4];
                    model.faces_.push_back({a, b, b + 24, a + 24});
                }
            }
        }
    }
    const glm::dvec3 air[] = {
        {1.5, 1.5, .5},
        {3.5, 1.5, .5}
    };
    const glm::dvec3 web[] = {
        {2.5, 1.5, .5}
    };
    Options design;
    design.expected_euler_  = -2;
    design.expected_shells_ = 1;
    design.void_samples_    = air;
    design.solid_samples_   = web;
    for (auto strategy : {RepairStrategy::POLYGONS, RepairStrategy::TRIANGLES}) {
        auto     mesh = model.Pack();
        Pipeline pipeline;
        pipeline.strategy_ = strategy;
        Report audit;
        Require(
            pipeline.Run(mesh, design, &audit) && audit.details_.bridged_rims_ == 2 &&
                audit.IsClean() && Inspect(mesh).IsClean() && std::abs(Volume(mesh) - 13.) < 1.e-6,
            "two independent bores");
    }
}

/**
 * @brief Preserves custom normals and discontinuous texture samples away from a cap.
 */
void RetainNormals() {
    Model model;
    model.Prism();
    model.faces_.pop_back();
    auto mesh = model.Pack(1);
    mesh.CalcFacesNormal();
    mesh.CalcVerticesNormal();
    const auto normal        = glm::normalize(glm::vec3(-.1f, -.1f, -1.f));
    mesh.FacesNormal()[0]    = normal;
    mesh.VerticesNormal()[0] = normal;
    const auto report        = Verify(mesh, 1.);
    Require(
        report.changed_faces_.empty() && mesh.FacesNormal()[0] == normal &&
            mesh.VerticesNormal()[0] == normal && report.details_.inferred_faces_ == Ring{5},
        "retained normals and inferred lid");
}

/**
 * @brief Tests cavities, hollow islands and crossing bars with independent occupancy probes.
 */
void NestedCuts() {
    const auto box = [](Model& model, glm::vec3 low, glm::vec3 high, bool cavity = false) {
        const auto start = model.points_.size();
        model.Prism();
        for (auto& point : std::span(model.points_).subspan(start)) {
            point = low + point * (high - low);
        }
        if (cavity) {
            for (auto& face : std::span(model.faces_).last(6)) {
                std::ranges::reverse(face);
            }
        }
    };
    const auto bar = [&](Model& model, float begin, float end) {
        box(model, {begin, 4, 4}, {end, 6, 6});
    };
    Model hollow;
    box(hollow, {}, {10, 10, 10});
    auto solid = hollow;
    box(hollow, {2, 2, 2}, {8, 8, 8}, true);

    size_t     failures = 0;
    const auto check    = [&](Model model, double expected, bool hasCavity, bool hasBar) {
        for (int axis = 0; axis < 3; ++axis) {
            for (auto strategy : {RepairStrategy::POLYGONS, RepairStrategy::TRIANGLES}) {
                auto     soup = model.Pack();
                Pipeline pipeline;
                pipeline.strategy_ = strategy;
                Report report;
                if (!pipeline.Run(soup, {}, &report) || !report.IsClean() ||
                    !soup.IsManifoldSurface(true) || std::abs(Volume(soup) - expected) > 1.e-6 ||
                    ContainsMaterial(soup, glm::dvec3(7.5)) == hasCavity ||
                    ContainsMaterial(soup, glm::dvec3(5.25)) != hasBar) {
                    ++failures;
                }
            }
            for (auto& p : model.points_) {
                p = {p.y, p.z, p.x};
            }
        }
    };

    check(hollow, 784, true, false);
    bar(solid, 4, 12);
    check(solid, 1008, false, true);
    auto island = hollow;
    bar(island, 4, 7);
    check(island, 796, true, true);

    auto inside = hollow;
    bar(inside, 4, 9);
    /*
     * A brace and a cavity share one enclosing body. Without material
     * metadata either may be reversed independently by the importer.
     */
    for (unsigned signs = 0; signs < 8; ++signs) {
        auto candidate = inside;
        for (unsigned shell = 0; shell < 3; ++shell) {
            if (signs & (1u << shell)) {
                for (auto& ring : std::span(candidate.faces_).subspan(6 * shell, 6)) {
                    std::ranges::reverse(ring);
                }
            }
        }
        for (int axis = 0; axis < 3; ++axis) {
            for (auto strategy : {RepairStrategy::POLYGONS, RepairStrategy::TRIANGLES}) {
                Pipeline pipeline;
                pipeline.strategy_ = strategy;
                auto        mesh   = candidate.Pack(1);
                Report      report;
                const auto* original = mesh.Vertices().Data();
                Require(
                    !pipeline.Run(mesh, {}, &report) &&
                        report.repair_error_ == RepairError::AMBIGUOUS_MATERIAL &&
                        report.details_.ambiguous_shells_.size() == 2 &&
                        mesh.Vertices().Data() == original,
                    "unmarked crossing shells");
                const uint32_t positive[] = {12}, negative[] = {6};
                Options        options;
                options.solid_faces_  = positive;
                options.cavity_faces_ = negative;
                Require(
                    pipeline.Run(mesh, options, &report) && report.IsClean() &&
                        mesh.IsManifoldSurface(true) && std::abs(Volume(mesh) - 800.) < 1.e-6 &&
                        !ContainsMaterial(mesh, glm::dvec3(7.5)) &&
                        ContainsMaterial(mesh, glm::dvec3(5.25)),
                    "marked crossing shells");
            }
            for (auto& p : candidate.points_) {
                p = {p.y, p.z, p.x};
            }
        }
    }
    /*
     * The legacy convention is safe only with a trusted relative winding.
     * Retain the original positive and globally reversed test cases.
     */
    for (bool reversed : {false, true}) {
        auto oriented = inside;
        if (reversed) {
            for (auto& ring : oriented.faces_) {
                std::ranges::reverse(ring);
            }
        }
        for (unsigned axis = 0; axis < 3; ++axis) {
            for (auto strategy : {RepairStrategy::POLYGONS, RepairStrategy::TRIANGLES}) {
                Pipeline pipeline;
                pipeline.strategy_ = strategy;
                Options options;
                options.trust_shell_winding_ = true;
                auto mesh                    = oriented.Pack();
                Require(
                    pipeline.Run(mesh, options) && Inspect(mesh).IsClean() &&
                        std::abs(Volume(mesh) - 800.) < 1.e-6,
                    "trusted winding");
            }
            for (auto& point : oriented.points_) {
                point = {point.y, point.z, point.x};
            }
        }
    }
    auto through = hollow;
    bar(through, 4, 12);
    check(through, 808, true, true);
    /*
     * Near a right angle the two rounded clipping planes can produce a
     * retraced sliver. Probe both the core and the surrounding empty space.
     */
    for (unsigned i = 0; i < 100; ++i) {
        const auto c = std::cos(i * .0334), t = std::sin(i * .0334);
        const auto rotate = [&](glm::dvec3 p) {
            const auto x = c * p.x - t * p.y, y = t * p.x + c * p.y;
            return glm::dvec3(x, y * c - p.z * t, y * t + p.z * c);
        };
        auto rotated = through;
        for (auto& p : rotated.points_) {
            p = rotate(p);
        }
        for (auto strategy : {RepairStrategy::POLYGONS, RepairStrategy::TRIANGLES}) {
            auto     mesh = rotated.Pack();
            Pipeline pipeline;
            pipeline.strategy_ = strategy;
            Report report;
            if (!pipeline.Run(mesh, {}, &report) || !report.IsClean() ||
                std::abs(Volume(mesh) / 808. - 1.) > 1.e-5 ||
                !ContainsMaterial(mesh, rotate(glm::dvec3(5.25))) ||
                ContainsMaterial(mesh, rotate(glm::dvec3(7.5)))) {
                std::cerr << "angle case " << i
                          << " triangle=" << (strategy == RepairStrategy::TRIANGLES)
                          << " error=" << int(report.repair_error_) << '\n';
                throw std::runtime_error("rotated nested cut");
            }
        }
    }

    auto open = through;
    open.faces_.erase(open.faces_.begin() + 14);
    check(open, 808, true, true);
    box(through, {3, 2.5, 3}, {4, 3.5, 4});
    check(through, 809, true, true);

    auto twice = hollow;
    box(twice, {4, 3, 3}, {12, 4, 4});
    box(twice, {4, 6, 6}, {12, 7, 7});
    check(twice, 796, true, false);

    auto full = hollow;
    bar(full, -2, 12);
    check(full, 824, true, true);
    box(full, {3, 2.5, 3}, {7, 3.5, 7});
    box(full, {4, 2.75, 4}, {6, 3.25, 6}, true);
    check(full, 838, true, true);
    if (failures) {
        std::cerr << failures << " incorrect nested solids out of 60\n";
    }
    Require(!failures, "nested cut regression");
}

/**
 * @brief Exercises thin hollow walls, through bars, damaged lids and inverted input orientation.
 * @param cases Number of different bar sections and wall thicknesses.
 */
void ThinWalls(uint32_t cases) {
    for (uint32_t seed = 0; seed < cases; ++seed) {
        const double wall = double(1 + (seed / 9) % 47) / double(1u << (6 + seed % 9));
        const double y    = (192 + seed % 61) / 64.;
        const double z    = (192 + seed / 61 % 53) / 64.;
        Model        model;
        const auto   box = [&](glm::vec3 low, glm::vec3 high, bool negative) {
            const auto start = model.points_.size();
            model.Prism();
            for (auto& point : std::span(model.points_).subspan(start)) {
                point = low + (high - low) * point;
            }
            if (negative != bool(seed % 2)) {
                for (auto& ring : std::span(model.faces_).last(6)) {
                    std::ranges::reverse(ring);
                }
            }
        };
        box({}, glm::vec3(10), false);
        box(glm::vec3(wall), glm::vec3(10 - wall), true);
        box({-1, y, z}, {11, y + 2, z + 2}, false);
        if (seed % 3 == 0) {
            model.faces_.erase(model.faces_.begin() + 14);
        }
        if (seed % 4 == 0) {
            model.faces_.push_back(model.faces_[3]);
        }
        if (seed % 5 == 0) {
            std::ranges::reverse(model.faces_[9]);
        }
        const auto expected = 1000. - std::pow(10. - 2 * wall, 3) + 4. * (12. - 2 * wall);
        for (auto strategy : {RepairStrategy::POLYGONS, RepairStrategy::TRIANGLES}) {
            Pipeline pipeline;
            pipeline.strategy_ = strategy;
            auto       mesh    = model.Pack(1);
            Report     report;
            const bool ok = pipeline.Run(mesh, {}, &report);
            const auto euler =
                2LL * static_cast<int64_t>(mesh.FacesCount() + mesh.VerticesCount()) -
                static_cast<int64_t>(mesh.FacesIndices().Count());
            if (!ok || !report.IsClean() || !mesh.IsManifoldSurface(true) ||
                std::abs(Volume(mesh) - expected) > 1.e-6 || euler != 4 ||
                !ContainsMaterial(mesh, {wall * .5, 2., 2.}) ||
                ContainsMaterial(mesh, {wall * 1.5, 2., 2.}) ||
                !ContainsMaterial(mesh, {5., y + 1., z + 1.})) {
                std::cerr << "hollow seed=" << seed << " error=" << int(report.repair_error_)
                          << " triangle=" << (strategy == RepairStrategy::TRIANGLES)
                          << " volume=" << Volume(mesh) << " expected=" << expected
                          << " euler2=" << euler << '\n';
                throw std::runtime_error("hollow bar penetration");
            }
        }
    }
}

/**
 * @brief Verifies rejection of inferred caps and over-budget edits before committing any data.
 */
void FeatureLimits() {
    Model box;
    box.Prism();
    box.faces_.pop_back();
    auto    open = box.Pack(1);
    Options measured;
    measured.require_measured_surface_ = true;
    const auto failure                 = Reject(open, measured);
    Require(failure.preservation_failed_ && failure.details_.inferred_surface_, "unmeasured lid");
    const auto filled = Verify(open, 1.);
    Require(
        filled.details_.inferred_surface_ && !filled.details_.support_deviation_, "inferred lid");

    Model thin;
    thin.Prism();
    for (auto& point : thin.points_) {
        point.z *= 1.e-4f;
    }
    thin.Prism({1000000, 0, 0});
    auto        separate = thin.Pack();
    const auto* position = separate.Vertices().Data();
    Report      preserved;
    Require(
        Repair(separate, {}, &preserved) && preserved.IsClean() && !preserved.details_.committed_ &&
            position == separate.Vertices().Data(),
        "remote component must not collapse a thin wall");

    Model fans;
    fans.Prism();
    fans.Prism({1, 1, 1}, false, true);
    auto    touching = fans.Pack();
    Options locked;
    locked.max_local_motion_ = 0;
    Reject(touching, locked);
    const auto cleared = Verify(touching, 2.);
    Require(
        cleared.details_.max_local_motion_ > 0 &&
            cleared.details_.max_local_motion_ <= Options{}.max_local_motion_,
        "fractional movement");
}

/**
 * @brief Builds one closed swept loop with two different rectangular sections crossing.
 * @param width Half width of both arms.
 * @param height Half height of the thick arm.
 * @param thin Half height of the thin arm inside the crossing.
 * @return Closed oriented surface whose signed volume counts the overlap twice.
 */
Model Weave(float width, float height, float thin) {
    Model                                     mesh;
    const std::array<std::array<float, 5>, 7> stations{
        {{-4, 0, -1, 1, height},
         {0, 0, 0, 1, height},
         {4, 0, -1, 1, height},
         {4, 4, -1, -1, height},
         {0, 4, 1, -1, thin},
         {0, -4, 1, -1, thin},
         {-4, -4, -1, -1, height}}
    };
    for (const auto& [x, y, u, v, h] : stations) {
        for (auto z : {-h, h}) {
            const auto first = z < 0 ? -width : width;
            for (auto step : {first, -first}) {
                mesh.points_.emplace_back(x + step * u, y + step * v, z);
            }
        }
    }
    for (uint32_t base = 0; base < mesh.points_.size(); base += 4) {
        const uint32_t next = (base + 4) % mesh.points_.size();
        for (uint32_t i = 0; i < 4; ++i) {
            const auto j = (i + 1) % 4;
            mesh.faces_.push_back({base + i, base + j, next + j, next + i});
        }
    }
    return mesh;
}

/**
 * @brief Compares self cuts and a crossing through a missing wall to exact overlap volumes.
 * @param cases Number of different section combinations.
 */
void ContinuousCrossings(uint32_t cases) {
    for (uint32_t seed = 0; seed < cases; ++seed) {
        const float width    = (64 + seed % 53) / 256.f;
        const float height   = (144 + seed / 53 % 61) / 256.f;
        const float thin     = (37 + seed / 3233 % 49) / 256.f;
        auto        mesh     = Weave(width, height, thin);
        auto        closed   = mesh.Pack();
        const auto  expected = Volume(closed) - 8. * width * width * thin;
        const auto  first    = Inspect(closed);
        Require(first.watertight_ && !first.intersections_.empty(), "continuous crossing input");
        if (!seed) {
            Options locked;
            locked.max_changed_faces_ = 0;
            Require(Reject(closed, locked).preservation_failed_, "self-cut rollback");
            locked.max_changed_faces_ = std::numeric_limits<size_t>::max();
            locked.max_deviation_     = 1.e-5;
            Require(Reject(closed, locked).preservation_failed_, "crossing deviation");
        }
        const auto single = Verify(closed, expected);
        Require(
            single.details_.reconstructed_exterior_ && single.retained_faces_ >= 20,
            "crossing localized to two arms");

        /*
         * The lower block pierces the thick arm. Its missing side terminates
         * on the paired internal wall and crosses the top of the arm.
         */
        mesh.Prism({2, -.5f, 0});
        mesh.Prism({2, -.5f, 1}, false, true);
        mesh.faces_.erase(mesh.faces_.begin() + 30);
        auto       mixed    = mesh.Pack(2);
        const auto target   = expected + 2. - 2. * width * height;
        const auto input    = mixed;
        const auto repaired = Verify(mixed, target);
        Pipeline   triangles;
        triangles.strategy_ = RepairStrategy::TRIANGLES;
        auto   converted    = input;
        Report result;
        Require(
            triangles.Run(converted, {}, &result) && result.IsClean() &&
                CheckSelfIntersections(converted) == IntersectionStatus::CLEAR &&
                std::abs(Volume(converted) - target) < 1.e-5,
            "triangulated mixed crossing");
        Require(
            repaired.details_.removed_faces_ == 2 && repaired.details_.cap_sizes_ == Ring{4} &&
                repaired.details_.reconstructed_exterior_,
            "joint repair stages");
        for (size_t i = 0; i < mixed.VerticesCount(); ++i) {
            const auto p = mixed.Vertices()[i];
            Require(
                glm::distance(p, mixed.VerticesColor()[i]) < 1.e-5 &&
                    glm::distance(glm::vec2(p), mixed.VerticesUv()[i]) < 1.e-5,
                "cut attributes");
        }
        Require(
            mixed.FacesVerticesUv().Count() == mixed.FacesIndices().Count(), "cap UV completeness");
        auto* vertices = mixed.Vertices().Data();
        Require(
            Verify(mixed, target).changed_faces_.empty() && vertices == mixed.Vertices().Data(),
            "mixed repair idempotence");
    }
}

/**
 * @brief Threads the same rectangular pipe repeatedly through its own horizontal span.
 * @param crossings Odd number of penetrations along one closed loop.
 * @param seed Section variation and damage phase.
 * @param triangular Run the explicitly triangulated path.
 * @param damage Inject short edges, retraces and collapsed faces at every penetration.
 */
void CrossingChain(uint32_t crossings, uint32_t seed, bool triangular, bool damage = false) {
    const auto width = (85 + seed % 25) / 256.f;
    const auto high  = (160 + seed / 25 % 40) / 256.f;
    const auto low   = (48 + seed / 1000 % 23) / 256.f;
    Model      mesh;
    const auto station = [&](float x, float y, int u, int v, float h) {
        for (float z : {-h, h}) {
            const auto first = z < 0 ? -width : width;
            for (float s : {first, -first}) {
                mesh.points_.emplace_back(x + u * s, y + v * s, z);
            }
        }
    };
    const float end = 4.f * (crossings - 1) + 3;
    station(-3, 0, -1, 1, high);
    for (uint32_t i = 0; i < crossings; ++i) {
        station(4.f * i, 0, 0, 1, high);
    }
    station(end, 0, -1, 1, high);
    station(end, 3, -1, -1, high);
    for (uint32_t i = crossings; i > 0; --i) {
        const auto sign = i % 2 ? 1 : -1;
        const auto x    = 4.f * (i - 1);
        station(x, sign * 3.f, sign, -1, low);
        station(x, -sign * 3.f, sign, -1, low);
    }
    station(-3, -3, -1, -1, high);
    for (uint32_t base = 0; base < mesh.points_.size(); base += 4) {
        const uint32_t next = (base + 4) % mesh.points_.size();
        for (uint32_t i = 0; i < 4; ++i) {
            const auto j = (i + 1) % 4;
            mesh.faces_.push_back({base + i, base + j, next + j, next + i});
        }
    }
    /*
     * Choose the reference diagonals after rounding the transformed coordinates.
     * A warped quad can choose a different diagonal after a rigid rotation.
     */
    const auto rotateSection = [&](size_t start) {
        for (auto& point : std::span(mesh.points_).subspan(start)) {
            if (seed % 3 == 1) {
                point = {point.y, point.z, point.x};
            }
            if (seed % 3 == 2) {
                point = {point.z, point.x, point.y};
            }
            if (seed % 5 == 3) {
                point = {.8 * point.x - .6 * point.y, .6 * point.x + .8 * point.y, point.z};
            }
        }
    };
    const auto originalPoints = mesh.points_.size();
    rotateSection(0);
    const auto raw   = mesh.Pack();
    const auto check = Inspect(raw);
    Require(
        check.manifold_ && check.watertight_ && !check.intersections_.empty(),
        "single woven shell");

    /*
     * Every column passes through both arms at the crossing. Count material
     * shared by the arms just once when subtracting the buried column volume.
     */
    const auto overlap  = 8. * width * width * low;
    const auto hidden   = high * (width - .25) + 2. * width * low * (1.25 - width);
    const auto expected = Volume(raw) + crossings * (2. - hidden - overlap);
    for (uint32_t i = 0; i < crossings; ++i) {
        const auto x     = 4.f * i - .5f;
        const auto start = mesh.faces_.size();
        Model      column;
        column.Prism({x, .25f, 0});
        column.Prism({x, .25f, 1}, false, true);
        const auto offset = mesh.points_.size();
        mesh.points_.insert(mesh.points_.end(), column.points_.begin(), column.points_.end());
        for (auto& ring : column.faces_) {
            for (auto& v : ring) {
                v += offset;
            }
            mesh.faces_.push_back(std::move(ring));
        }
        mesh.faces_.erase(mesh.faces_.begin() + start + 2);
        if ((i + seed) % 3 == 0) {
            std::ranges::reverse(mesh.faces_[start + 3]);
        }
        if (damage) {
            /*
             * Insert an extra short side at the lower wall and a repeated
             * corner on another polygon. Each upper face keeps a measured
             * paired side underneath an almost flat four-corner remnant.
             */
            auto& lower  = mesh.faces_[start + 1];
            auto  sample = mesh.points_[lower.front()];
            sample.y     = std::nextafter(sample.y, 1.f);
            lower.insert(lower.begin() + 1, uint32_t(mesh.points_.size()));
            mesh.points_.push_back(sample);
            auto& wall = mesh.faces_[start + 4];
            wall.insert(wall.begin() + 1, {wall.front(), wall.back(), wall.front()});

            const auto a = uint32_t(offset + 8), b = a + 1;
            const auto first = uint32_t(mesh.points_.size());
            mesh.points_.push_back({x + .25f, .25f, 2});
            mesh.points_.push_back({x + .75f, .25f, 2});
            mesh.faces_.push_back({a, first, b, first + 1});
            mesh.faces_.push_back({a, b});
        }
    }
    /*
     * Open one side of the continuous tube at the same seam as a damaged
     * column. Rotate the fully assembled input, including its UV seams.
     */
    if (seed % 2) {
        mesh.faces_.erase(mesh.faces_.begin() + 4 * (seed % crossings) + 1);
    }
    rotateSection(originalPoints);
    auto       soup  = mesh.Pack();
    const auto input = Inspect(soup);
    Require(
        !input.non_manifold_edges_.empty() && !input.open_edges_.empty() &&
            !input.intersections_.empty(),
        "joint defects");
    if (damage) {
        Require(
            input.degenerate_faces_.size() >= 3 * crossings &&
                input.degenerate_edges_.size() >= crossings,
            "missing injected degeneracies");
    }
    Pipeline pipeline;
    pipeline.strategy_ = triangular ? RepairStrategy::TRIANGLES : RepairStrategy::POLYGONS;
    Report     report;
    const auto startTime = std::chrono::steady_clock::now();
    if (!pipeline.Run(soup, {}, &report)) {
        std::cerr << "crossings=" << crossings << " seed=" << seed << " triangles=" << triangular
                  << " error=" << int(report.repair_error_)
                  << " contacts=" << report.details_.contact_pairs_ << '\n';
        throw std::runtime_error("interlaced crossing repair");
    }
    const double elapsed =
        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - startTime)
            .count();
    Require(
        report.IsClean() && soup.IsManifoldSurface(true) &&
            CheckSelfIntersections(soup) == IntersectionStatus::CLEAR,
        "interlaced manifold");
    if (damage) {
        std::vector<Edge> edges;
        Ring              faces;
        Require(
            report.details_.degeneracies_.status_ == StageStatus::APPLIED &&
                FindDegeneracies(soup, edges, faces) && edges.empty() && faces.empty() &&
                Inspect(soup).IsClean(),
            "packed chain degeneracies");
    }
    const auto error = std::abs(Volume(soup) / expected - 1.);
    if (error > 1.e-6) {
        std::cerr << "seed=" << seed << " triangles=" << triangular << " volume=" << Volume(soup)
                  << " reference=" << expected << " relative=" << error << '\n';
    }
    Require(error <= 1.e-6, "interlaced volume");
    const auto euler = 2LL * static_cast<int64_t>(soup.VerticesCount() + soup.FacesCount()) -
                       static_cast<int64_t>(soup.FacesIndices().Count());
    Require(euler == -4LL * crossings, "interlaced handles");
    /*
     * The Euler characteristic alone would not reveal an extra component
     * offset by a lost handle. Check reachability using only exported rings.
     */
    Ring parent(soup.VerticesCount());
    std::iota(parent.begin(), parent.end(), 0u);
    const auto root = [&](uint32_t v) {
        while (parent[v] != v) {
            parent[v] = parent[parent[v]];
            v         = parent[v];
        }
        return v;
    };
    const auto indices = soup.FacesIndices().View();
    size_t     cursor  = 0;
    for (auto n : soup.FacesVerticesCount().View()) {
        const auto anchor = root(indices[cursor]);
        for (size_t j = 1; j < n; ++j) {
            parent[root(indices[cursor + j])] = anchor;
        }
        cursor += n;
    }
    for (uint32_t i = 1; i < parent.size(); ++i) {
        Require(root(i) == root(0), "interlaced connectivity");
    }
    if (crossings >= 100) {
        std::cout << "faces=" << mesh.faces_.size() << " result=" << soup.FacesCount()
                  << " volume_error=" << error << " repair_ms=" << elapsed << "\n";
    }
}

/**
 * @brief Exercises welded partitions, unsafe coordinate ranges and isolated slivers.
 */
void DefectChecks() {
    Model pair;
    pair.Prism();
    pair.Prism({1, 0, 0}, false, true);
    auto welded = pair.Pack();
    Require(Inspect(welded).non_manifold_edges_.size() == 4, "raw edge incidence");
    Require(Verify(welded, 2).retained_faces_ == 10 && welded.FacesCount() == 10, "welded wall");

    auto broken              = pair.Pack();
    broken.FacesIndices()[0] = UINT32_MAX;
    Require(Reject(broken).repair_error_ == RepairError::INVALID_INPUT, "invalid index");
    auto infinite            = pair.Pack();
    infinite.Vertices()[0].x = std::numeric_limits<float>::infinity();
    Require(Reject(infinite).invalid_vertices_ == Ring{0}, "invalid coordinate");

    Model mixed;
    mixed.Prism();
    mixed.Prism({1, 1, 0}, false, true);
    mixed.Prism({4, 0, 0});
    mixed.Prism({4.5, .5, .5});
    auto       simultaneous = mixed.Pack();
    const auto repaired     = Verify(simultaneous, 3.875);
    Require(
        repaired.details_.moved_vertices_ > 0 && repaired.details_.reconstructed_exterior_,
        "independent pinch and penetration");

    Model sliver;
    sliver.Prism();
    sliver.points_.insert(
        sliver.points_.end(),
        {
            {  2,     0, 0},
            {  3,     0, 0},
            {2.5, 1.e-9, 0}
    });
    sliver.faces_.push_back({8, 9, 10});
    auto thin = sliver.Pack();
    Require(Reject(thin).repair_error_ == RepairError::TOPOLOGY, "isolated sliver");

    Model seam;
    seam.Prism();
    for (auto& vertex : seam.faces_.back()) {
        auto point = seam.points_[vertex];
        point.z += 2.e-7f;
        vertex = seam.points_.size();
        seam.points_.push_back(point);
    }
    auto crack = seam.Pack();
    Require(Verify(crack, 1).details_.stitched_pairs_ == 4, "close seam");

    Model tiny;
    tiny.Prism();
    tiny.points_.push_back({1.e-9, 0, 0});
    tiny.faces_[1].insert(tiny.faces_[1].begin() + 1, 8);
    auto collapsed = tiny.Pack();
    Require(Verify(collapsed, 1).details_.collapsed_edges_ == 1, "short edge");
}

/**
 * @brief Checks a flat diagonal, a protected chart, an actual fold and cumulative weld drift.
 */
void DegeneracyGuards() {
    /*
     * Split the top into four triangles. The interior sample lies on or
     * just above the diagonal. A planar flip must leave all points intact.
     */
    for (float offset : {0.f, 1.e-7f, 1.e-4f}) {
        Model model;
        model.Prism();
        model.faces_.pop_back();
        model.points_.push_back({.5f, .5f + offset, 1});
        model.faces_.insert(
            model.faces_.end(),
            {
                {4, 5, 6},
                {4, 6, 8},
                {6, 7, 8},
                {7, 4, 8}
        });
        Options limits;
        limits.require_measured_surface_ = true;
        limits.minimum_area_             = .0001;

        for (auto strategy : {RepairStrategy::POLYGONS, RepairStrategy::TRIANGLES}) {
            Pipeline pipeline;
            pipeline.strategy_ = strategy;
            auto   input       = model.Pack(2);
            auto   mesh        = input;
            Report report;
            Require(Inspect(input, limits).degenerate_faces_ == Ring{6}, "thin source face");
            Require(
                pipeline.Run(mesh, limits, &report) && report.IsClean() &&
                    report.details_.committed_ && !report.details_.inferred_surface_ &&
                    report.details_.flipped_diagonals_ == 1 &&
                    report.details_.degeneracies_.status_ == StageStatus::APPLIED &&
                    std::ranges::equal(input.Vertices().View(), mesh.Vertices().View()) &&
                    std::abs(Volume(mesh) - 1.) < 1.e-7 && Inspect(mesh, limits).IsClean(),
                "coplanar sliver diagonal");
            if (strategy == RepairStrategy::POLYGONS) {
                Require(report.changed_faces_ == Ring{5, 6}, "only planar pair changed");
            }
            for (size_t i = 0; i < mesh.FacesIndices().Count(); ++i) {
                Require(mesh.FacesVerticesUv()[i].x == mesh.FacesIndices()[i], "paired chart");
            }

            const std::array<uint32_t, 1> lock{5};
            auto                          locked = limits;
            locked.protected_faces_              = lock;
            mesh                                 = input;
            const auto* original                 = mesh.FacesIndices().Data();
            Require(
                !pipeline.Run(mesh, locked, &report) && report.preservation_failed_ &&
                    mesh.FacesIndices().Data() == original && !report.details_.committed_,
                "protected diagonal");

            auto folded = input;
            folded.Vertices()[8].z += .00001f;
            Require(
                !pipeline.Run(folded, limits, &report) && !report.details_.flipped_diagonals_ &&
                    !report.details_.committed_,
                "fold must not be flattened");
        }
    }

    /*
     * A stray sample with the lowest index must not pull the real corner
     * away from the otherwise unmodified bottom and adjacent wall.
     */
    Model early;
    early.Prism();
    early.points_.push_back(early.points_[0]);
    early.points_[0] = {1.e-8f, 0, 0};
    for (auto& face : early.faces_) {
        std::ranges::replace(face, 0u, 8u);
    }
    early.faces_[1].insert(early.faces_[1].begin() + 1, 0);
    auto anchored = early.Pack();
    Require(
        Verify(anchored, 1.).changed_faces_ == Ring{1} &&
            std::ranges::find(anchored.Vertices().View(), glm::vec3(0)) !=
                anchored.Vertices().View().end(),
        "measured corner survives reindexing");

    Model chain;
    chain.Prism();
    for (unsigned i = 1; i <= 8; ++i) {
        chain.points_.push_back({i * 1.e-7f, 0, 0});
        chain.faces_[1].insert(chain.faces_[1].begin() + i, 7 + i);
    }
    auto mesh = chain.Pack();
    Require(
        Reject(mesh).details_.degeneracies_.status_ == StageStatus::FAILED,
        "transitive contractions cannot consume a feature");

    /*
     * No usable face survives this input. Diagnostics still select the
     * original rings and an invalid index clears both output buffers.
     */
    chain.faces_ = {
        {},
        {0},
        {0, 1},
        {0, 0, 1, 1}
    };
    auto              empty = chain.Pack(1);
    std::vector<Edge> edges;
    Ring              faces;
    Require(
        FindDegeneracies(empty, edges, faces) && faces == Ring{0, 1, 2, 3} && !Repair(empty),
        "zero-area model");
    empty.FacesIndices()[empty.FacesVerticesStart()[2]] = UINT32_MAX;
    Require(
        !FindDegeneracies(empty, edges, faces) && edges.empty() && faces.empty(),
        "invalid two-corner face");
}

/**
 * @brief Challenges rollback on unreadable source buffers and incompatible preservation limits.
 * @param damaged Model containing coincident paths, short sides and an unsupported ring.
 * @param seed Determines which source field to invalidate or which limit to enforce.
 * @param policy Repair strategy to exercise, with cleanup enabled.
 */
void CheckDegenerateRollback(const Soup& damaged, unsigned seed, const Pipeline& policy) {
    auto                          mesh = damaged;
    Options                       limits;
    const auto                    failure = seed % 6;
    const auto                    face    = uint32_t((seed / 6) % mesh.FacesCount());
    const std::array<uint32_t, 1> lock{3};
    switch (failure) {
    case 0: mesh.FacesVerticesCount()[face] = UINT32_MAX; break;
    case 1: mesh.FacesIndices()[0] = UINT32_MAX; break;
    case 2:
        mesh.Vertices()[seed % mesh.VerticesCount()].z = std::numeric_limits<float>::infinity();
        break;
    case 3:  limits.protected_faces_ = lock; break;
    case 4:  limits.max_changed_faces_ = 0; break;
    default: limits.expected_shells_ = 2; break;
    }

    const auto  before  = mesh;
    const auto* indices = mesh.FacesIndices().Data();
    const auto* points  = mesh.Vertices().Data();
    const auto* chart   = mesh.FacesVerticesUv().Data();
    Report      report;
    if (failure < 3) {
        std::vector<Edge> edges{
            {0, 1}
        };
        Ring faces{1};
        Require(
            !FindDegeneracies(mesh, edges, faces) && edges.empty() && faces.empty(),
            "invalid layout returned a selection");
    }
    Require(
        !policy.Run(mesh, limits, &report) && !report.details_.committed_ &&
            report.repair_error_ != RepairError::NONE &&
            (failure < 3 ? !report.valid_ : report.preservation_failed_) &&
            indices == mesh.FacesIndices().Data() && points == mesh.Vertices().Data() &&
            chart == mesh.FacesVerticesUv().Data() &&
            std::ranges::equal(before.Vertices().View(), mesh.Vertices().View()) &&
            std::ranges::equal(before.FacesIndices().View(), mesh.FacesIndices().View()) &&
            std::ranges::equal(
                before.FacesVerticesCount().View(), mesh.FacesVerticesCount().View()) &&
            std::ranges::equal(before.FacesVerticesUv().View(), mesh.FacesVerticesUv().View()),
        "damaged model rollback");
}

/**
 * @brief Exercises compacted slots, padded UVs and a redundant strip on an intact crease.
 * @param seed Reproducible dimensions, strip layout, invalidation and cyclic shifts.
 */
void CheckDegenerateModel(unsigned seed) {
    /*
     * Binary fractions give exact corners and independent closed reference volumes.
     * Alternate convex and concave caps, with a separate warped reference every fourth run.
     */
    Model intact;
    intact.Prism({}, seed % 2);
    const float width = 1.f + float(seed % 401) / 256.f;
    const float depth = 1.f + float(seed / 401 % 251) / 256.f;
    for (auto& point : intact.points_) {
        point.x *= width;
        point.y *= depth;
    }
    if (seed % 4 == 2) {
        intact.points_[6].z += .125f;
    }
    const auto reference = intact.Pack();
    const auto volume    = Volume(reference);
    auto       broken    = intact;

    /*
     * The first side of the bottom cap is used by a genuine adjacent pair.
     * Add an almost collinear strip across that side. No hole fill is required.
     */
    const auto first = uint32_t(broken.points_.size());
    const auto drift = seed % 3 ? 1.e-9f : 0.f;
    broken.points_.push_back({.25f * width, drift, 0});
    broken.points_.push_back({.75f * width, drift, 0});
    Ring strip = seed % 2 ? Ring{0, first, 1, first + 1} : Ring{0, first, first + 1, 1};
    std::rotate(strip.begin(), strip.begin() + (seed / 3) % 4, strip.end());
    broken.faces_.push_back(strip);

    /*
     * A zero-length side, nested inverse steps, and a two-corner ring
     * test the shared cleanup with a surviving original chart on each wall.
     */
    broken.points_.push_back({0, 1.e-9f, 0});
    auto& wall = broken.faces_[intact.faces_.front().size()];
    wall.insert(wall.begin() + 1, first + 2);
    std::rotate(wall.begin(), wall.begin() + (seed / 7) % wall.size(), wall.end());
    auto& spur = broken.faces_[2];
    spur.insert(spur.begin() + 1, {first, first + 1, first, spur.front()});
    std::rotate(spur.begin(), spur.begin() + seed % spur.size(), spur.end());
    broken.faces_.insert(broken.faces_.begin() + 3, Ring{0, 1});
    const auto        original = broken.Pack(seed % 3);
    const auto        scan     = Inspect(original);
    std::vector<Edge> edges;
    Ring              faces;
    Require(
        FindDegeneracies(original, edges, faces) && scan.HasDegeneracies() &&
            scan.degenerate_edges_ == edges && scan.degenerate_faces_ == faces &&
            std::ranges::binary_search(faces, 3u) &&
            std::ranges::binary_search(faces, uint32_t(original.FacesCount() - 1)) &&
            std::ranges::binary_search(edges, Edge{0, first + 2}),
        "original degenerate selections");

    for (auto strategy : {RepairStrategy::POLYGONS, RepairStrategy::TRIANGLES}) {
        Pipeline policy;
        policy.strategy_      = strategy;
        auto        candidate = original;
        Report      report;
        const auto* source          = candidate.FacesIndices().Data();
        policy.repair_degeneracies_ = false;
        Require(
            !policy.Run(candidate, {}, &report) &&
                report.details_.degeneracies_.status_ == StageStatus::DISABLED &&
                report.repair_error_ == RepairError::DEGENERATE &&
                candidate.FacesIndices().Data() == source && !report.details_.committed_,
            "disabled degeneracy cleanup");
        policy.repair_degeneracies_ = true;
        CheckDegenerateRollback(original, seed, policy);
        Options strict;
        strict.require_measured_surface_ = true;
        if (!policy.Run(candidate, strict, &report)) {
            throw std::runtime_error(
                "strip seed " + std::to_string(seed) + " strategy " +
                std::to_string(int(strategy)) + " error " +
                std::to_string(int(report.repair_error_)));
        }
        Require(
            report.details_.degeneracies_.status_ == StageStatus::APPLIED && report.IsClean() &&
                Inspect(candidate).IsClean() && IsWatertight(candidate) &&
                CheckSelfIntersections(candidate) == IntersectionStatus::CLEAR &&
                FindDegeneracies(candidate, edges, faces) && edges.empty() && faces.empty() &&
                std::ranges::equal(candidate.Vertices().View(), reference.Vertices().View()) &&
                std::abs(Volume(candidate) - volume) < 1.e-7 && !report.details_.inferred_surface_,
            "degenerate cleanup geometry");
        if (strategy == RepairStrategy::POLYGONS) {
            Require(
                candidate.FacesCount() == reference.FacesCount() &&
                    report.retained_faces_ == reference.FacesCount() - 2 &&
                    candidate.FacesVerticesCount()[0] == intact.faces_[0].size(),
                "local original polygons");
        }
        for (size_t i = 0; i < candidate.FacesIndices().Count(); ++i) {
            Require(
                candidate.FacesVerticesUv()[i].x == candidate.FacesIndices()[i],
                "trimmed corner chart");
        }

        const auto* verified = candidate.FacesIndices().Data();
        Require(
            policy.Run(candidate, strict, &report) && report.IsClean() &&
                !report.details_.committed_ && candidate.FacesIndices().Data() == verified &&
                report.details_.degeneracies_.status_ == StageStatus::UNCHANGED,
            "repeated cleanup must be a no-op");
    }
}

/**
 * @brief Reports the exact failing sample for deterministic replay.
 * @param count Number of models to exercise on both strategies.
 */
void DegenerateRepairs(unsigned count) {
    for (unsigned seed = 0; seed < count; ++seed) {
        try {
            CheckDegenerateModel(seed);
        } catch (const std::exception& error) {
            std::cerr << "degenerate seed=" << seed << " invariant=" << error.what() << '\n';
            throw;
        }
    }
}

/**
 * @brief Audits an independent OFF result or repairs the matching input.
 * @param file Path to a mesh submitted by the comparison script.
 * @param repair Run the candidate or only inspect a reference result.
 */
void Measure(const char* file, bool repair) {
    const auto soup = SoupIO::LoadFile(file);
    Require(bool(soup), "OFF import");
    Report report;
    if (repair) {
        if (!Repair(*soup, {}, &report)) {
            std::cout << "rejected,0,0,0,0\n";
            return;
        }
    } else {
        report = Inspect(*soup);
    }
    const auto polygons =
        std::ranges::count_if(soup->FacesVerticesCount().View(), [](auto n) { return n > 3; });
    std::cout << (report.IsClean() ? "clean" : "defects") << ',' << soup->FacesCount() << ','
              << polygons << ',' << std::setprecision(12) << Volume(*soup) << ','
              << report.retained_faces_ << '\n';
}

}

/**
 * @brief Runs the regression matrix in release builds.
 * @param argc Number of command line arguments.
 * @param argv Optional --degeneracies, --weave, --cavities or --tangle batch size,
 * --damaged-chain, --chain or --chain-triangles count, or --repair or --inspect with an OFF file.
 * @return Zero after every independent invariant passes.
 */
int main(int argc, char** argv) {
    if (argc == 3) {
        const std::string_view operation(argv[1]);
        if (operation == "--degeneracies") {
            const auto count = std::stoul(argv[2]);
            Require(count && count <= 100000, "degenerate sample count");
            DegenerateRepairs(count);
            std::cout << count << " mixed degeneracy cases passed on both paths\n";
            return 0;
        }
        if (operation == "--tubes") {
            const auto count = std::stoul(argv[2]);
            Require(count && count <= 100000, "tube sample count");
            OpenTubes(count);
            std::cout << "Verified " << count << " annular openings per strategy\n";
            return 0;
        }
        if (operation == "--cavities") {
            const auto count = std::stoul(argv[2]);
            Require(count > 0 && count <= 61 * 53, "distinct hollow cases");
            ThinWalls(count);
            std::cout << count << " hollow models passed on both paths\n";
            return 0;
        }
        if (operation == "--tangle") {
            const auto count = std::stoul(argv[2]);
            Require(count > 0 && count <= 23000, "distinct network count");
            for (uint32_t i = 0; i < count; ++i) {
                const auto seed = (i * 7919u) % 23000u;
                for (bool triangular : {false, true}) {
                    CrossingChain(3 + 2 * (i / 5 % 5), seed, triangular);
                }
            }
            std::cout << count << " mixed networks passed on both paths\n";
            return 0;
        }
        if (operation == "--damaged-chain") {
            const auto crossings = std::stoul(argv[2]);
            Require(
                crossings > 0 && crossings % 2 == 1 && crossings <= 10001, "odd count up to 10001");
            for (bool triangles : {false, true}) {
                for (unsigned axis = 0; axis < 3; ++axis) {
                    CrossingChain(crossings, axis, triangles, true);
                }
            }
            std::cout << crossings << " damaged penetrations in each of six runs passed\n";
            return 0;
        }
        if (operation == "--chain" || operation == "--chain-triangles") {
            const auto crossings = std::stoul(argv[2]);
            Require(
                crossings > 0 && crossings % 2 == 1 && crossings <= 10001, "odd count up to 10001");
            CrossingChain(crossings, 0, operation == "--chain-triangles");
            std::cout << crossings << " interlaced crossings passed\n";
            return 0;
        }
        if (operation == "--weave") {
            const auto cases = std::stoul(argv[2]);
            Require(cases > 0 && cases <= 53 * 61 * 49, "distinct sweep count");
            ContinuousCrossings(cases);
            std::cout << cases << " loop and mixed crossing pairs passed\n";
            return 0;
        }
        Require(operation == "--repair" || operation == "--inspect", "mode");
        Measure(argv[2], operation == "--repair");
        return 0;
    }
    Polygons();
    ExactMatches();
    Singularities();
    EdgeQueries();
    FaceQueries();
    AnalyticContacts();
    ArenaChecks();
    Intersections();
    PipelineChecks();
    WarpedFaces();
    SharedEar();
    FoldedWalls();
    LocalRepairs();
    CollapsedCorners();
    DefectChecks();
    DegeneracyGuards();
    DegenerateRepairs(12);
    OpenTubes(16);
    MixedScales();
    PerforatedPlate();
    RetainNormals();
    NestedCuts();
    CrossedContours();
    LongContour();
    WovenLids();
    FeatureLimits();
    ThinWalls(12);
    ContinuousCrossings(3);
    CrossingChain(5, 1, false);
    CrossingChain(5, 1, false, true);
    CrossingChain(5, 1, true, true);
    CrossingChain(5, 1, true);
    CrossingChain(7, 8858, false);
    CrossingChain(7, 11483, true);
    std::cout << "Soup doctor checks passed\n";
}
