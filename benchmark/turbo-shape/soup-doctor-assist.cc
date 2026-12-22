/**
 * @file soup-doctor-assist.cc
 * @brief Verifies interactive intent, automatic equivalence, publication and rollback.
 */

#include <soup/doctor/assist/session.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <iostream>
#include <limits>
#include <numbers>
#include <stdexcept>
#include <string>
#include <string_view>

namespace {

using namespace XOS::TS;
using namespace XOS::TS::SoupDoctor;
using Ring = std::vector<uint32_t>;

/**
 * @brief Enforces the same checks in debug and optimized builds.
 * @param valid Test predicate.
 * @param reason Failure description.
 * @throws std::runtime_error When the expectation is violated.
 */
void Require(bool valid, const char* reason) {
    if (!valid) {
        throw std::runtime_error(reason);
    }
}

/**
 * @brief Builds measured polygons with a discontinuous corner chart and padded input buffers.
 * @param points Original vertices.
 * @param faces Original cycles.
 * @return Independent attributed mesh.
 */
Soup Build(const std::vector<glm::vec3>& points, const std::vector<Ring>& faces) {
    size_t corners = 0;
    for (const auto& face : faces) {
        corners += face.size();
    }
    const auto n = points.size(), m = faces.size();
    Soup       mesh(n, 0, n, n, 0, corners + m, m, m, corners);
    for (size_t i = 0; i < n; ++i) {
        mesh.Vertices()[i]      = points[i];
        mesh.VerticesColor()[i] = points[i];
        mesh.VerticesUv()[i]    = {points[i].x, points[i].y};
    }
    size_t offset = 0, uv = 0;
    for (size_t f = 0; f < m; ++f) {
        mesh.FacesVerticesStart()[f] = offset;
        mesh.FacesVerticesCount()[f] = faces[f].size();
        for (auto v : faces[f]) {
            mesh.FacesIndices()[offset++] = v;
            mesh.FacesVerticesUv()[uv++]  = {float(v), float(f)};
        }
        mesh.FacesIndices()[offset++] = 12345;
    }
    return mesh;
}

/**
 * @brief Constructs a unit box missing only its top.
 * @return Attributed open model.
 */
Soup Box() {
    return Build(
        {
            {0, 0, 0},
            {1, 0, 0},
            {1, 1, 0},
            {0, 1, 0},
            {0, 0, 1},
            {1, 0, 1},
            {1, 1, 1},
            {0, 1, 1}
    },
        {{3, 2, 1, 0}, {0, 1, 5, 4}, {1, 2, 6, 5}, {2, 3, 7, 6}, {3, 0, 4, 7}});
}

/**
 * @brief Measures oriented volume without using the repair triangulation.
 * @param mesh Closed result with planar convex faces.
 * @return Volume in model units.
 */
double Volume(const Soup& mesh) {
    const auto starts = mesh.FacesVerticesStart().View();
    const auto point  = [&](size_t index) {
        return glm::dvec3(mesh.Vertices()[mesh.FacesIndices()[index]]);
    };
    double sum    = 0;
    size_t offset = 0;
    for (size_t f = 0; f < mesh.FacesCount(); ++f) {
        const size_t first = starts.empty() ? offset : starts[f];
        offset             = first + mesh.FacesVerticesCount()[f];
        for (size_t i = first + 2; i < offset; ++i) {
            sum += glm::dot(point(first), glm::cross(point(i - 1), point(i)));
        }
    }
    return sum / 6.;
}

/**
 * @brief Compares every model buffer including padding, corner seams and normals.
 * @param left Baseline model.
 * @param right Retained or restored version.
 * @return True for identical data.
 */
bool Same(const Soup& left, const Soup& right) {
    const auto equal = [](const auto& a, const auto& b) {
        return std::ranges::equal(a.View(), b.View());
    };
    return equal(left.Vertices(), right.Vertices()) &&
           equal(left.VerticesNormal(), right.VerticesNormal()) &&
           equal(left.VerticesColor(), right.VerticesColor()) &&
           equal(left.VerticesUv(), right.VerticesUv()) &&
           equal(left.FacesNormal(), right.FacesNormal()) &&
           equal(left.FacesIndices(), right.FacesIndices()) &&
           equal(left.FacesVerticesCount(), right.FacesVerticesCount()) &&
           equal(left.FacesVerticesStart(), right.FacesVerticesStart()) &&
           equal(left.FacesVerticesUv(), right.FacesVerticesUv()) &&
           equal(left.LooseEdgesIndices(), right.LooseEdgesIndices());
}

/**
 * @brief Tests exact tip reconstruction, strict refusal, history and alternate proposals.
 */
void PeakHistory() {
    auto mesh = Box();
    mesh.CalcFacesNormal();
    mesh.CalcVerticesNormal();
    const auto  original = mesh;
    const auto* data     = mesh.Vertices().Data();
    Session     session(mesh);
    const auto& index = session.Analyze();
    Require(
        index.boundaries_.size() == 1 && index.regions_.size() == 1 &&
            index.regions_[0].faces_.size() == 4 && index.shells_.size() == 1,
        "opening selection");
    Require(session.DeferBoundary(0) && !session.Repair(), "deferred publication");
    Require(
        session.SetPeak({.5f, .5f, 2.f}) && session.KeepSolid({.5, .5, 1.5}) &&
            session.KeepVoid({.9, .9, 1.8}) && session.ProtectEdge(0, 1),
        "apex selection");

    /*
     * Locks and measured-only mode remain authoritative even with a supplied tip.
     */
    Options strict;
    strict.require_measured_surface_ = true;
    Require(!session.Preview({}, strict).IsValid() && !session.Commit(), "strict cap");
    strict.require_measured_surface_ = false;
    strict.max_deviation_            = .01;
    Require(!session.Preview({}, strict).IsValid(), "peak deviation");
    auto preview = session.Preview();
    Require(
        preview.IsValid() && std::abs(Volume(*preview.Mesh()) - 4. / 3.) < 1.e-6 &&
            preview.Audit().details_.inferred_faces_.size() == 4,
        "peak volume");
    Pipeline triangles;
    triangles.strategy_ = RepairStrategy::TRIANGLES;
    auto alternative    = session.Preview(triangles);
    Require(
        alternative.IsValid() && alternative.Mesh()->FacesCount() == 14 &&
            std::abs(Volume(*alternative.Mesh()) - 4. / 3.) < 1.e-6,
        "triangle fan");
    Require(mesh.Vertices().Data() == data && Same(mesh, original), "preview isolation");
    Require(
        session.Commit(preview) && !session.Commit(alternative) && mesh.FacesCount() == 9 &&
            mesh.VerticesCount() == 9 && Inspect(mesh).IsClean(),
        "selected preview");
    Require(
        mesh.Vertices().Data() != preview.Mesh()->Vertices().Data() && Same(mesh, *preview.Mesh()),
        "independent buffers");
    Require(session.Undo() && Same(mesh, original) && !session.Undo(), "undo exact source");
    Require(
        session.Preview().IsValid() && session.Redo() && Same(mesh, *preview.Mesh()),
        "redo after preview");
    Require(session.Undo() && !session.Commit(preview), "stale history token");
    session.Clear();
    Require(
        session.ProtectRegion(0) && session.ProtectFaces({0, 1}) && session.CapBoundary() &&
            session.Repair() && mesh.FacesCount() == 6 && !session.Redo() &&
            std::abs(Volume(mesh) - 1.) < 1.e-6,
        "branch replaces redo");
    const auto* closed = mesh.Vertices().Data();
    Require(
        session.Repair() && mesh.Vertices().Data() == closed && session.Undo() &&
            Same(mesh, original),
        "no-op keeps undo history");
}

/**
 * @brief Checks each possible side on a padded mesh before and after compaction.
 */
void EdgeIndex() {
    const std::vector<Ring> faces = {
        {4, 3, 2, 1},
        {1, 2, 6, 5},
        {2, 3, 7, 6},
        {3, 4, 8, 7},
        {4, 1, 5, 8}
    };
    auto mesh = Build(
        {
            {9, 9, 9},
            {0, 0, 0},
            {1, 0, 0},
            {1, 1, 0},
            {0, 1, 0},
            {0, 0, 1},
            {1, 0, 1},
            {1, 1, 1},
            {0, 1, 1}
    },
        faces);
    const auto  original = mesh;
    Session     edit(mesh);
    const auto& index = edit.Analyze();
    for (uint32_t a = 0; a <= mesh.VerticesCount(); ++a) {
        for (uint32_t b = 0; b <= mesh.VerticesCount(); ++b) {
            bool expected = false;
            for (const auto& face : faces) {
                auto previous = face.back();
                for (auto vertex : face) {
                    expected |= (a == previous && b == vertex) || (a == vertex && b == previous);
                    previous = vertex;
                }
            }
            Require(index.HasEdge(a, b) == expected, "side lookup agrees with raw rings");
        }
    }
    Require(
        !index.HasEdge(1, UINT32_MAX) && edit.ProtectEdge(8, 7) && edit.ProtectEdge(7, 8) &&
            edit.Repair() && mesh.VerticesCount() == 8 && edit.Analyze().HasEdge(7, 6) &&
            !edit.Analyze().HasEdge(8, 7) && edit.Undo() && Same(original, mesh) &&
            edit.Analyze().HasEdge(8, 7),
        "renumbered edges and history");
}

/**
 * @brief Checks revision identity, invalid commands, rejected probes and external edits.
 */
void Refusals() {
    auto       mesh     = Box();
    const auto baseline = mesh;
    Session    session(mesh);
    Session    foreign(mesh);
    auto       candidate = session.Preview();
    Require(candidate.IsValid() && !foreign.Commit(candidate), "foreign handle");
    session.Cancel();
    Require(!session.Commit(candidate) && !session.Commit(), "cancel invalidates handle");
    candidate = session.Preview();
    Require(
        !session.ProtectFaces({0, 999}) && !session.Commit(candidate) && !session.Repair(),
        "invalid lock");
    Require(!session.BridgeBoundaries(), "no second rim");
    Require(!session.BridgeBoundaries(0, 0) && !session.Commit(), "self bridge");
    Require(!session.ProtectEdge(0, 2) && !session.KeepVoid({0, 0, NAN}), "invalid selection");
    session.Clear();
    Require(session.SetPeak(0, {2, 2, 4}) && !session.Repair(), "folded fan");
    session.Clear();
    Require(
        session.KeepVoid({.5, .5, .5}) && !session.Repair() &&
            session.LastPreview().Audit().preservation_failed_,
        "void guard");
    session.Clear();
    Require(session.KeepSolid({.5, .5, 1.2}) && !session.Repair(), "missing peak guard");
    Require(Same(mesh, baseline), "failed edit retained input");
    session.Clear();
    candidate                   = session.Preview();
    mesh.FacesVerticesUv()[0].y = 99;
    Require(!session.Commit(candidate) && mesh.FacesVerticesUv()[0].y == 99, "external chart");
    mesh = baseline;
    Require(session.Repair(), "recovered source");
    mesh.VerticesColor()[0].x = 77;
    Require(!session.Undo() && mesh.VerticesColor()[0].x == 77, "external edit before undo");
    auto invalid              = Box();
    invalid.FacesIndices()[0] = UINT32_MAX;
    Session corrupt(invalid);
    Require(
        !corrupt.Analyze().report_.valid_ && !corrupt.Repair() &&
            invalid.FacesIndices()[0] == UINT32_MAX,
        "malformed input");
}

/**
 * @brief Constructs a steep lip beyond automatic matching confidence.
 * @param seed Controls the number of sides, relief and rotation.
 * @return Measured tube with both upper boundaries open.
 */
Soup Tube(unsigned seed) {
    const auto             n        = 4 + seed % 21;
    const auto             relief   = .65 + .25 * double(seed / 21 % 101) / 100.;
    const auto             rotation = .031 * double(seed / 2121);
    std::vector<glm::vec3> points;
    std::vector<Ring>      faces;
    for (unsigned layer = 0; layer < 4; ++layer) {
        const auto radius = layer < 2 ? 2. : 1.;
        const auto z      = layer == 3 ? 2. - relief : (layer == 1 ? 2. : 0.);
        for (unsigned i = 0; i < n; ++i) {
            const double angle = rotation + 2. * std::numbers::pi * i / n;
            points.emplace_back(radius * std::cos(angle), radius * std::sin(angle), z);
        }
    }
    for (unsigned i = 0; i < n; ++i) {
        const auto j = (i + 1) % n;
        faces.push_back({i, j, n + j, n + i});
        faces.push_back({2 * n + j, 2 * n + i, 3 * n + i, 3 * n + j});
        faces.push_back({j, i, 2 * n + i, 2 * n + j});
    }
    return Build(points, faces);
}

/**
 * @brief Verifies a live preview cannot change the independent automatic entry points.
 */
void AutomaticIsolation() {
    auto       mesh     = Tube(0);
    const auto original = mesh;
    Session    edit(mesh);
    Require(edit.BridgeBoundaries() && edit.Preview().IsValid(), "guided preview");

    Report audit;
    Require(
        !Repair(mesh, {}, &audit) && audit.repair_error_ == RepairError::BOUNDARY &&
            Same(mesh, original),
        "automatic ignores live selection");
    Require(edit.Commit() && Inspect(mesh).IsClean(), "preview remains available");

    for (auto strategy : {RepairStrategy::POLYGONS, RepairStrategy::TRIANGLES}) {
        Pipeline pipeline;
        pipeline.strategy_ = strategy;
        auto    automatic  = Box();
        auto    guided     = automatic;
        Session fresh(guided);
        Require(
            pipeline.Run(automatic) && fresh.Repair(pipeline) && Same(automatic, guided),
            "empty session agrees with pipeline");
    }
}

/**
 * @brief Checks both fans are selectable at a pinch with exclusively manifold edges.
 */
void PinchSelection() {
    auto mesh = Build(
        {
            { 0,  0,  0},
            { 1,  0,  0},
            { 0,  1,  0},
            { 0,  0,  1},
            {-1,  0,  0},
            { 0, -1,  0},
            { 0,  0, -1}
    },
        {{0, 2, 1}, {0, 1, 3}, {0, 3, 2}, {1, 2, 3}, {0, 4, 5}, {0, 6, 4}, {0, 5, 6}, {4, 6, 5}});
    Session     edit(mesh);
    const auto& regions = edit.Analyze().regions_;
    const auto  pinch   = std::ranges::find(regions, Defect::NON_MANIFOLD, &Region::defect_);
    Require(
        pinch != regions.end() && pinch->edges_.empty() && pinch->vertices_ == Ring{0} &&
            pinch->faces_ == Ring{0, 1, 2, 4, 5, 6} && edit.ProtectRegion(pinch - regions.begin()),
        "pinch incident faces");
}

/**
 * @brief Confirms the manual choice resolves ambiguity without weakening automatic rejection.
 * @param count Number of distinct models in each strategy.
 */
void SteepRims(unsigned count) {
    for (unsigned seed = 0; seed < count; ++seed) {
        const auto input  = Tube(seed);
        const auto n      = 4 + seed % 21;
        const auto relief = 2. - input.Vertices()[3 * n].z;
        /*
         * The top is a ruled annulus. Integrate horizontal sections of
         * linearly increasing radius and subtract the unit-radius bore.
         */
        const auto area     = .5 * n * std::sin(2. * std::numbers::pi / n);
        const auto expected = area * (6. - 4. * relief / 3.);
        for (auto strategy : {RepairStrategy::POLYGONS, RepairStrategy::TRIANGLES}) {
            Pipeline pipeline;
            pipeline.strategy_ = strategy;
            auto        mesh   = input;
            Session     session(mesh);
            const auto& analysis = session.Analyze();
            Require(analysis.boundaries_.size() == 2 && analysis.regions_.size() == 2, "two rims");
            Require(!session.Repair(pipeline) && Same(mesh, input), "unsafe auto fit");
            Require(
                session.BridgeBoundaries() && session.KeepVoid({0, 0, 1.9}) &&
                    session.KeepSolid({1.25, 0, .5}) && session.ProtectEdge(n, n + 1),
                "guide bore");
            Options limits;
            limits.expected_euler_  = 0;
            limits.expected_shells_ = 1;
            auto result             = session.Preview(pipeline, limits);
            Require(
                result.IsValid() && session.Commit() && Inspect(mesh).IsClean() &&
                    result.Audit().details_.bridged_rims_ == 1 &&
                    std::abs(Volume(mesh) - expected) < 1.e-5,
                "guided volume and bore");
            Require(
                std::ranges::equal(mesh.Vertices().View(), input.Vertices().View()),
                "rim positions");
            if (strategy == RepairStrategy::POLYGONS) {
                Require(
                    result.Audit().changed_faces_.empty() && mesh.FacesCount() == 4 * n &&
                        result.Audit().retained_faces_ == 3 * n &&
                        std::ranges::equal(
                            input.FacesVerticesUv().View(),
                            mesh.FacesVerticesUv().View().first(input.FacesVerticesUv().Count())),
                    "preserved attributed walls");
            }
            Require(
                session.Undo() && Same(mesh, input) && session.Redo() && Same(mesh, *result.Mesh()),
                "rim history");
        }
    }
}

/**
 * @brief Checks two deliberately independent lids against the through-hole interpretation.
 */
void IndependentCaps() {
    auto    mesh = Tube(0);
    Session session(mesh);
    Require(
        session.BridgeBoundaries(0, 1) && !session.CapBoundary(1) && !session.Repair(),
        "conflicting rim choices");
    Require(
        session.ResetBoundary(0) && session.CapBoundary(0) && session.CapBoundary(1),
        "separate lids");
    const auto lids = session.Preview();
    Require(
        lids.IsValid() && lids.Audit().details_.euler_ == 2 &&
            lids.Audit().details_.inferred_faces_.size() == 2,
        "independent closure");
    Require(
        session.KeepVoid({0, 0, 1.9}) && !session.Commit(lids) && !session.Repair() &&
            !session.Undo(),
        "forbidden closure");
}

/**
 * @brief Verifies picking a shell by any source face and retaining a measured edge.
 */
void Materials() {
    std::vector<glm::vec3> points;
    std::vector<Ring>      faces;
    const auto             add = [&](glm::vec3 low, glm::vec3 high) {
        const uint32_t base = points.size();
        const auto     box  = Box();
        for (auto point : box.Vertices().View()) {
            points.push_back(low + (high - low) * point);
        }
        for (size_t i = 0; i < 5; ++i) {
            auto& ring = faces.emplace_back();
            for (auto v : box.FacesIndices().View().subspan(box.FacesVerticesStart()[i], 4)) {
                ring.push_back(base + v);
            }
        }
        faces.push_back({base + 4, base + 5, base + 6, base + 7});
    };
    add({}, glm::vec3(10));
    add(glm::vec3(2), glm::vec3(8));
    add({4, 4, 4}, {9, 6, 6});
    for (unsigned signs = 0; signs < 8; ++signs) {
        auto rings = faces;
        for (size_t i = 0; i < rings.size(); ++i) {
            if ((signs >> (i / 6)) & 1) {
                std::ranges::reverse(rings[i]);
            }
        }
        for (auto strategy : {RepairStrategy::POLYGONS, RepairStrategy::TRIANGLES}) {
            Pipeline pipeline;
            pipeline.strategy_  = strategy;
            auto       mesh     = Build(points, rings);
            const auto original = mesh;
            Session    session(mesh);
            Require(
                session.Analyze().shells_.size() == 3 &&
                    !session.Analyze().report_.intersections_.empty() &&
                    !session.Repair(pipeline) &&
                    session.LastPreview().Audit().repair_error_ == RepairError::AMBIGUOUS_MATERIAL,
                "unmarked shells");
            Require(
                session.MarkSolid(6) && session.MarkCavity(10) && session.MarkSolid(14) &&
                    session.KeepVoid({7, 7, 7}) && session.KeepSolid({5, 5, 5}) &&
                    session.Repair(pipeline) && std::abs(Volume(mesh) - 800.) < 1.e-5 &&
                    Inspect(mesh).IsClean(),
                "material intent");
            Require(
                session.Undo() && session.ProtectEdge(17, 18) && !session.Repair(pipeline) &&
                    session.LastPreview().Audit().preservation_failed_ && Same(mesh, original) &&
                    session.Redo(),
                "buried sharp edge rollback");
        }
    }
}

/**
 * @brief Measures the interactive phases of closing a densely sampled cylindrical wall.
 * @param locks Number of distinct vertical features chosen over the full height.
 */
void Measure(unsigned locks) {
    constexpr unsigned kSides  = 192;
    constexpr unsigned kLevels = 260;
    constexpr unsigned kWall   = (kLevels + 1) * kSides;

    std::vector<glm::vec3> points;
    std::vector<Ring>      faces;
    points.reserve(2 * kWall);
    faces.reserve((2 * kLevels + 1) * kSides);

    for (unsigned wall = 0; wall < 2; ++wall) {
        const double radius = 2. - wall;
        for (unsigned layer = 0; layer <= kLevels; ++layer) {
            for (unsigned i = 0; i < kSides; ++i) {
                const auto angle = 2. * std::numbers::pi * i / kSides;
                points.emplace_back(
                    radius * std::cos(angle), radius * std::sin(angle), 2. * layer / kLevels);
                if (layer == kLevels) {
                    continue;
                }
                const auto a = wall * kWall + layer * kSides + i;
                const auto b = a - i + (i + 1) % kSides;
                faces.push_back(
                    wall ? Ring{b, a, a + kSides, b + kSides} : Ring{a, b, b + kSides, a + kSides});
                if (!wall && !layer) {
                    faces.push_back({b, a, kWall + a, kWall + b});
                }
            }
        }
    }

    const auto original  = Build(points, faces);
    auto       automatic = original;
    auto       mesh      = original;
    Require(locks <= kLevels * kSides, "too many locks");

    using Clock      = std::chrono::steady_clock;
    const auto start = Clock::now();
    Require(Repair(automatic), "automatic tube");
    const auto repaired = Clock::now();
    Session    edit(mesh);
    Require(edit.BridgeBoundaries(), "identify inner rim");
    const auto analyzed = Clock::now();

    for (unsigned i = 0; i < locks; ++i) {
        const auto id = kWall + i * (kLevels * kSides) / locks;
        Require(edit.ProtectEdge(id, id + kSides), "select vertical feature");
    }
    const auto selected = Clock::now();
    const auto preview  = edit.Preview();
    const auto prepared = Clock::now();
    Require(preview.IsValid() && edit.Commit(preview), "commit tube");
    const auto committed = Clock::now();

    const auto volume = 3. * kSides * std::sin(2. * std::numbers::pi / kSides);
    Require(
        Same(mesh, automatic) && Inspect(mesh).IsClean() && preview.Audit().details_.euler_ == 0 &&
            std::abs(Volume(mesh) - volume) < 1.e-5,
        "closed bore");
    Require(
        edit.Undo() && Same(mesh, original) && edit.Redo() && Same(mesh, automatic),
        "attributed wall history");

    const auto ms = [](auto begin, auto end) {
        return std::chrono::duration<double, std::milli>(end - begin).count();
    };
    std::cout
        << "faces,locks,automatic_ms,analysis_ms,selection_ms,preview_ms,commit_ms,session_ms\n"
        << original.FacesCount() << ',' << locks << ',' << ms(start, repaired) << ','
        << ms(repaired, analyzed) << ',' << ms(analyzed, selected) << ',' << ms(selected, prepared)
        << ',' << ms(prepared, committed) << ',' << ms(repaired, committed) << '\n';
}

}

/**
 * @brief Executes regression or a larger parameter sweep of the same checked cases.
 * @param argc Number of command-line arguments.
 * @param argv Optional profile count, or --timing followed by the number of locked edges.
 * @return Zero when every assertion succeeds.
 */
int main(int argc, char** argv) {
    if (argc == 3 && std::string_view(argv[1]) == "--timing") {
        const auto locks = std::stoul(argv[2]);
        Require(locks <= UINT32_MAX, "invalid lock count");
        Measure(static_cast<unsigned>(locks));
        return 0;
    }
    const auto count = argc == 2 ? std::stoul(argv[1]) : 32;
    Require(count > 0 && count <= 100000, "invalid sample count");
    AutomaticIsolation();
    PinchSelection();
    PeakHistory();
    EdgeIndex();
    Refusals();
    IndependentCaps();
    Materials();
    SteepRims(count);
    std::cout << "Guided soup repair passed for " << count << " tube profiles per strategy\n";
    return 0;
}
