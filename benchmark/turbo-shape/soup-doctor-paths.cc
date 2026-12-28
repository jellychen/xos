/**
 * @file soup-doctor-paths.cc
 * @brief Exercises rare local repairs, geometric limits and transactional rejection.
 */

#include <soup/doctor/closure-plan.h>
#include <soup/doctor/degeneracy.h>
#include <soup/doctor/doctor.h>
#include <soup/doctor/face-split.h>
#include <soup/doctor/envelope.h>
#include <soup/doctor/junctions.h>
#include <soup/doctor/material.h>
#include <soup/doctor/repair.h>
#include <soup/doctor/triangle-repair.h>

#ifdef TS_HAS_SOUP_ASSIST
#include <soup/doctor/assist/guidance.h>
#include <soup/doctor/assist/session.h>
#endif

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <iostream>
#include <limits>
#include <numbers>
#include <numeric>
#include <random>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>
#include <vector>

namespace {

using XOS::TS::Soup;
using namespace XOS::TS::SoupDoctor;
namespace Kernel = XOS::TS::SoupDoctor::Detail;
using Loop       = std::vector<uint32_t>;
using Faces      = std::vector<Loop>;
using Points     = std::vector<glm::vec3>;

/**
 * @brief Keeps every assertion active in optimized builds.
 * @param condition Required invariant.
 * @param message Diagnostic emitted on failure.
 * @throws std::runtime_error If the invariant fails.
 */
void Check(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

/**
 * @brief Exercises every public publication veto independently, including a single stale selection.
 */
void PublicationVetoes() {
    Report clean;
    clean.valid_ = clean.manifold_ = clean.complete_ = clean.watertight_ = true;
    Check(clean.IsClean(), "no defects");
    for (auto field :
         {&Report::valid_, &Report::manifold_, &Report::complete_, &Report::watertight_}) {
        auto result   = clean;
        result.*field = false;
        Check(!result.IsClean(), "an incomplete status was published");
    }
    const auto reject = [&](auto selection) {
        auto result = clean;
        (result.*selection).emplace_back();
        Check(!result.IsClean(), "a single defect selection was ignored");
        (result.*selection).clear();
        Check(result.IsClean(), "cleared selection still vetoes publication");
    };
    for (auto edges :
         {&Report::open_edges_,
          &Report::non_manifold_edges_,
          &Report::inconsistent_edges_,
          &Report::degenerate_edges_}) {
        reject(edges);
    }
    for (auto elements :
         {&Report::isolated_vertices_,
          &Report::invalid_vertices_,
          &Report::non_manifold_vertices_,
          &Report::coincident_vertices_,
          &Report::duplicate_faces_,
          &Report::degenerate_faces_,
          &Report::unresolved_faces_,
          &Report::reversed_faces_,
          &Report::zero_volume_shells_}) {
        reject(elements);
    }
    reject(&Report::intersections_);
}

/**
 * @brief Packs arbitrary rings, intentionally accepting invalid indices and empty faces.
 * @param points Model-space coordinates.
 * @param faces Ordered source loops.
 * @param colors Encode vertex positions as an independent color layer.
 * @param uv Store measured planar vertex coordinates.
 * @return Independent compact model.
 */
Soup Pack(const Points& points, const Faces& faces, bool colors = false, bool uv = false) {
    size_t count = 0;
    for (const auto& face : faces) {
        count += face.size();
    }
    Soup result(
        points.size(),
        0,
        colors ? points.size() : 0,
        uv ? points.size() : 0,
        0,
        count,
        0,
        faces.size(),
        0);
    if (uv) {
        for (size_t i = 0; i < points.size(); ++i) {
            result.VerticesUv()[i] = glm::vec2(points[i]);
        }
    }
    if (colors) {
        std::ranges::copy(points, result.VerticesColor().Data());
    }
    std::ranges::copy(points, result.Vertices().Data());
    size_t offset = 0;
    for (size_t i = 0; i < faces.size(); ++i) {
        result.FacesVerticesCount()[i] = faces[i].size();
        for (auto vertex : faces[i]) {
            result.FacesIndices()[offset++] = vertex;
        }
    }
    return result;
}

/**
 * @brief Adds a square prism with explicit per-component scale and an optional open top.
 * @param points Shared positions.
 * @param faces Accumulated polygon loops.
 * @param origin Lower corner.
 * @param size Side length.
 * @param open Leave the top perimeter open.
 */
void Box(Points& points, Faces& faces, glm::vec3 origin = {}, float size = 1.f, bool open = false) {
    const auto first = uint32_t(points.size());
    for (unsigned i = 0; i < 8; ++i) {
        points.push_back(origin + size * glm::vec3((i ^ (i >> 1)) & 1, (i >> 1) & 1, i >> 2));
    }
    Faces rings{
        {3, 2, 1, 0},
        {0, 1, 5, 4},
        {1, 2, 6, 5},
        {2, 3, 7, 6},
        {3, 0, 4, 7},
        {4, 5, 6, 7}
    };
    if (open) {
        rings.pop_back();
    }
    for (auto& face : rings) {
        for (auto& vertex : face) {
            vertex += first;
        }
        faces.push_back(std::move(face));
    }
}

/**
 * @brief Checks immutable input storage after a deliberately forbidden edit.
 * @param mesh Source to preserve.
 * @param policy Repair strategy or disabled stage.
 * @param limits Requested tolerances and locks.
 * @return Report describing the failure.
 */
Report Reject(Soup& mesh, const Pipeline& policy, const Options& limits = {}) {
    const auto* positions = mesh.Vertices().Data();
    const auto* indices   = mesh.FacesIndices().Data();
    const auto  before    = mesh;
    Report      report;
    Check(
        !policy.Run(mesh, limits, &report) && report.repair_error_ != RepairError::NONE &&
            !report.details_.committed_,
        "unexpected publication");
    Check(
        positions == mesh.Vertices().Data() && indices == mesh.FacesIndices().Data() &&
            std::ranges::equal(before.Vertices().View(), mesh.Vertices().View()) &&
            std::ranges::equal(before.FacesIndices().View(), mesh.FacesIndices().View()) &&
            std::ranges::equal(
                before.FacesVerticesCount().View(), mesh.FacesVerticesCount().View()),
        "rollback changed storage");
    return report;
}

/**
 * @brief Validates both input contracts and oriented material requirements.
 */
void InvalidInputs() {
    Points points;
    Faces  faces;
    Box(points, faces);
    auto       box      = Pack(points, faces);
    const auto infinity = std::numeric_limits<double>::infinity();
    for (double value : {-1., infinity, std::numeric_limits<double>::quiet_NaN()}) {
        for (auto field :
             {&Options::minimum_length_,
              &Options::minimum_area_,
              &Options::stitch_distance_,
              &Options::relative_tolerance_,
              &Options::max_local_motion_,
              &Options::max_deviation_,
              &Options::contact_clearance_}) {
            if ((field == &Options::contact_clearance_ && value < 0) ||
                (field == &Options::max_deviation_ && value == infinity)) {
                continue;
            }
            Options options;
            options.*field = value;
            bool threw     = false;
            try {
                static_cast<void>(Repair(box, options));
            } catch (const std::invalid_argument&) {
                threw = true;
            }
            Check(threw && Inspect(box).IsClean(), "invalid tolerance accepted");
        }
    }

    for (unsigned axis = 1; axis <= 2; ++axis) {
        std::array<glm::dvec3, 1> query{glm::dvec3(.5)};
        query.front()[axis] = infinity;
        Options constraints;
        constraints.solid_samples_ = query;
        Check(
            Reject(box, {}, constraints).details_.failed_solid_samples_ == std::vector<size_t>{0},
            "infinite sample accepted");
    }
    const Loop absent{uint32_t(faces.size())};
    Options    invalid;
    invalid.solid_faces_ = absent;
    Check(Reject(box, {}, invalid).repair_error_ == RepairError::INVALID_INPUT, "invalid shell id");
    Pipeline policy;
    policy.strategy_ = static_cast<RepairStrategy>(123);
    Reject(box, policy);
    policy                         = {};
    policy.keep_largest_component_ = true;
    Reject(box, policy);

    const std::array<glm::dvec3, 3> samples{
        {{.5, .5, .5}, {infinity, 0, 0}, {0, 0, 0}}
    };
    Options limits;
    limits.solid_samples_ = samples;
    Check(
        Reject(box, {}, limits).details_.failed_solid_samples_ == std::vector<size_t>{1, 2},
        "nonfinite or boundary sample");
    for (auto& face : faces) {
        std::ranges::reverse(face);
    }
    auto inverted           = Pack(points, faces);
    policy                  = {};
    policy.repair_manifold_ = false;
    Check(Reject(inverted, policy).repair_error_ == RepairError::TOPOLOGY, "locked inversion");

    for (const auto& bad : Faces{
             {0, 1, 2, 0, 3, 4},
             {0, 1, 2, 0, 3, 1, 3, 4},
             {0, 1, UINT32_MAX}
    }) {
        auto malformed = Pack(points, {bad});
        Check(
            CheckSelfIntersections(malformed) == IntersectionStatus::INCOMPLETE,
            "pinch classified clear");
        Reject(malformed, {});
    }
    auto line = Pack(
        points,
        {
            {0, 1}
    });
    std::vector<Edge> selected;
    Check(!FindOpenEdges(line, selected) && selected.empty(), "edge count on a two-corner ring");
    auto shortFace = Pack(
        points,
        {
            {0, 0, 0}
    });
    Reject(shortFace, {});

    /*
     * The 105 positions use a 256-slot index. Generate a deterministic
     * run of distinct keys in one bucket, then repeat its last point.
     */
    for (unsigned i = 1; points.size() < 104 && i < 100000; ++i) {
        uint64_t key = std::bit_cast<uint32_t>(float(i));
        for (unsigned axis = 0; axis < 3; ++axis) {
            key *= 0x9e3779b97f4a7c15ULL;
            key ^= key >> 32;
        }
        if ((key & 255) == 0) {
            points.emplace_back(float(i), 0, 0);
        }
    }
    points.push_back(points.back());
    const auto duplicate = Inspect(Pack(points, faces));
    Check(duplicate.coincident_vertices_ == Loop{103, 104}, "collision fallback lost duplicate");
    points.push_back(points.back());
    points.push_back(points[0]);
    Check(
        Inspect(Pack(points, faces)).coincident_vertices_ == Loop{0, 103, 104, 105, 106},
        "separate duplicate clusters in a crowded bucket");
}

/**
 * @brief Checks zero signed volume on coplanar tetrahedra in single and bulk audits.
 */
void FlatShells() {
    for (unsigned count : {1u, 80u}) {
        Points points;
        Faces  faces;
        for (unsigned i = 0; i < count; ++i) {
            const auto  a = uint32_t(points.size());
            const float x = 2.f * i;
            points.insert(
                points.end(),
                {
                    {    x, 0, 0},
                    {x + 1, 0, 0},
                    {x + 1, 1, 0},
                    {    x, 1, 0}
            });
            faces.insert(
                faces.end(),
                {
                    {a + 2, a + 1,     a},
                    {    a, a + 1, a + 3},
                    {a + 1, a + 2, a + 3},
                    {a + 2,     a, a + 3}
            });
        }
        auto               flat = Pack(points, faces);
        Kernel::PolygonMap map;
        Kernel::Geometry   geometry;
        Report             scan;
        Check(map.Build(flat, scan, {}) && geometry.Build(map, scan), "flat shell decomposition");
        geometry.Orientation(scan);
        Check(scan.zero_volume_shells_.size() == count, "zero volume shell selection");
        Check(!Inspect(flat).IsClean(), "flat solid accepted");
        if (count > 1) {
            Kernel::Material material;
            Check(!material.Build(geometry, map, {}, scan.details_), "zero-volume material");
        }
    }
}

/**
 * @brief Distinguishes a collapsed fin on a paired side from an unsupported isolated one.
 */
void ThinAttachments() {
    for (bool attached : {false, true}) {
        Points points;
        Faces  faces;
        Box(points, faces);
        points.emplace_back(.5f, 0, 0);
        if (attached) {
            faces.push_back({0, 1, 8});
        } else {
            points.insert(
                points.end(),
                {
                    {2, 0, 0},
                    {3, 0, 0},
                    {4, 0, 0}
            });
            faces.push_back({9, 10, 11});
        }
        auto mesh = Pack(points, faces);
        if (attached) {
            Report report;
            Check(
                Repair(mesh, {}, &report) && report.IsClean() && mesh.VerticesCount() == 8 &&
                    mesh.FacesCount() == 6 && report.changed_faces_ == Loop{6},
                "supported fin");
        } else {
            Reject(mesh, {});
        }
    }
}

/**
 * @brief Replaces the missing center pair on a gridded roof with two aligned quadrilaterals.
 */
void Strip() {
    Points points;
    Faces  faces;
    for (unsigned z = 0; z < 2; ++z) {
        for (unsigned y = 0; y < 4; ++y) {
            for (unsigned x = 0; x < 3; ++x) {
                points.emplace_back(x, y, z);
            }
        }
    }
    for (uint32_t i = 0; i < 9; ++i) {
        if (i % 3 == 2) {
            continue;
        }
        faces.push_back({i, i + 3, i + 4, i + 1});
        if (i < 3 || i >= 6) {
            faces.push_back({12 + i, 13 + i, 16 + i, 15 + i});
        }
    }
    const Loop outline{0, 1, 2, 5, 8, 11, 10, 9, 6, 3};
    auto       a = outline.back();
    for (auto b : outline) {
        faces.push_back({a, b, b + 12, a + 12});
        a = b;
    }
    auto   mesh = Pack(points, faces);
    Report report;
    Check(
        Repair(mesh, {}, &report) && report.IsClean() && report.changed_faces_.empty() &&
            report.details_.cap_sizes_ == Loop{4, 4} && mesh.FacesCount() == 22 &&
            mesh.VerticesCount() == 24,
        "aligned roof strips");
}

/**
 * @brief Checks the recursive planar triangulation and a real out-of-plane rejection.
 */
void LongEars() {
    for (bool warp : {false, true}) {
        Points points;
        Loop   perimeter(80);
        std::iota(perimeter.begin(), perimeter.end(), 0u);
        for (unsigned i = 0; i < perimeter.size(); ++i) {
            const auto angle = 2 * std::numbers::pi * i / perimeter.size();
            points.emplace_back(std::cos(angle), std::sin(angle), warp && i == 40 ? .1 : 0.);
        }
        Kernel::PolygonMap map;
        Report             scan;
        const auto         source = Pack(points, {perimeter});
        Check(map.Build(source, scan, {}), "long source");
        Check(!Kernel::StabilizeSource(map, map.polygons_), "unsplit parent accepted as triangle");
        Check(Kernel::SplitFragments(map), "long fragment split");
        const auto changes = Kernel::StabilizeSource(map, map.polygons_);
        Check((!warp || !changes) && map.polygons_.size() == 78, "warped perimeter changed");
        std::vector<Kernel::Ring> pieces;
        for (const auto& polygon : map.polygons_) {
            pieces.push_back(polygon.ring_);
        }
        const auto boundary = Kernel::TracePerimeter(pieces);
        Check(std::ranges::equal(boundary, perimeter), "long patch perimeter");
        Check(Kernel::FillPatches(map), "intact triangle batch");
        if (warp) {
            continue;
        }

        /*
         * No ear meets a minimum area larger than the entire patch. Reject both halves together.
         */
        map.area_ = 4;
        Check(!Kernel::StabilizeSource(map, map.polygons_), "unachievable ear area");
        for (size_t i = 0; i < pieces.size(); ++i) {
            Check(map.polygons_[i].ring_ == pieces[i], "partial replacement of a long patch");
        }
        std::swap(map.points_[3], map.points_[42]);
        Check(!Kernel::StabilizeSource(map, map.polygons_), "crossed source boundary");
        for (size_t i = 0; i < pieces.size(); ++i) {
            Check(map.polygons_[i].ring_ == pieces[i], "crossed boundary changed on failure");
        }
    }
}

/**
 * @brief Checks that a folded fan can be excised only with measured coverage of the old surface.
 */
void FoldedFan() {
    for (float z : {1.f, 1.03f}) {
        Points points;
        Faces  panels;
        Box(points, panels, {}, 1, true);
        Faces faces;
        for (const auto& ring : panels) {
            faces.push_back({ring[0], ring[1], ring[2]});
            faces.push_back({ring[2], ring[3], ring[0]});
        }
        points.emplace_back(.5f, .45f, z);
        faces.insert(
            faces.end(),
            {
                {4, 5, 6},
                {4, 6, 8},
                {6, 7, 8},
                {7, 4, 8}
        });
        const auto mesh = Pack(points, faces);
        if (z > 1) {
            Check(Inspect(mesh).IsClean(), "raised fold should remain untouched");
            continue;
        }
        for (unsigned mode = 0; mode < 4; ++mode) {
            Kernel::PolygonMap map;
            Kernel::Geometry   geometry;
            Report             scan;
            Check(
                map.Build(mesh, scan, {}) &&
                    geometry.Build(map, scan, Kernel::ContactQuery::PAIRS) &&
                    !geometry.pairs_.empty(),
                "expected folded roof contact");
            Pipeline policy;
            policy.strategy_               = RepairStrategy::TRIANGLES;
            policy.repair_watertight_      = mode != 1;
            policy.keep_largest_component_ = mode == 3;
            Options    limits;
            const Loop locked{10, 11, 12, 13};
            if (mode == 2) {
                limits.protected_faces_ = locked;
            }
            RepairDetails details;
            const auto    fixed = Kernel::RepairPatches(map, limits, policy, geometry, details);
            if (mode == 0 || mode == 3) {
                Check(
                    fixed && geometry.pairs_.empty() && details.excised_triangles_ > 0 &&
                        details.patch_passes_ == 1 && geometry.volumes_.size() == 1 &&
                        std::abs(geometry.volumes_[0] - 1.) < 1.e-7,
                    "fold patch geometry");
                Soup   target;
                Report changes;
                Check(
                    map.Pack(mesh, target, changes) && Inspect(target).IsClean(),
                    "packed fold patch");
            } else {
                Check(
                    (fixed == (mode == 2)) && !geometry.pairs_.empty() &&
                        !details.excised_triangles_,
                    "patch lock was ignored");
            }
        }

        /*
         * A second, much smaller closed part must survive patch growth.
         * Tighten the area check after initial indexing to exercise the
         * next pass on thin triangles outside the crossed roof.
         */
        points.insert(
            points.end(),
            {
                {    3,    0,    0},
                {3.01f,    0,    0},
                {    3, .01f,    0},
                {    3,    0, .01f}
        });
        faces.insert(
            faces.end(),
            {
                { 9, 11, 10},
                { 9, 10, 12},
                {10, 11, 12},
                {11,  9, 12}
        });
        const auto         split = Pack(points, faces);
        Kernel::PolygonMap map;
        Kernel::Geometry   geometry;
        Report             scan;
        Check(
            map.Build(split, scan, {}) && geometry.Build(map, scan, Kernel::ContactQuery::PAIRS) &&
                geometry.volumes_.size() == 2 && !geometry.pairs_.empty(),
            "fold with second part");
        map.area_ = .001;
        Pipeline policy;
        policy.strategy_ = RepairStrategy::TRIANGLES;
        RepairDetails details;
        Check(
            !Kernel::RepairPatches(map, {}, policy, geometry, details) &&
                details.patch_passes_ == 1 && geometry.volumes_.size() == 2,
            "erased thin closed component during a patch retry");
    }
}

/**
 * @brief Exercises the single-vertex clearance search and the contact-guided large-ring split.
 */
void OverlappingPanels() {
    for (unsigned count : {1u, 28u}) {
        Points points{
            {-1, 0, 0},
            { 1, 0, 0}
        };
        Faces faces{
            {0, 1},
            {1, 0}
        };
        for (unsigned i = 1; i <= count; ++i) {
            const auto angle = std::numbers::pi * i / (count + 1);
            faces[0].push_back(points.size());
            points.emplace_back(std::cos(angle), std::sin(angle), 0);
            faces[1].push_back(points.size());
            points.emplace_back(-std::cos(angle), .5 * std::sin(angle), 0);
        }
        Kernel::PolygonMap map;
        Kernel::Geometry   geometry;
        Report             scan;
        const auto         source = Pack(points, faces);
        Check(
            map.Build(source, scan, {}) && geometry.Build(map, scan, Kernel::ContactQuery::PAIRS) &&
                !geometry.pairs_.empty(),
            "missing panel overlap");
        const auto original = map.points_;
        Options    locked;
        const Loop fixed{0, 1};
        locked.protected_faces_  = fixed;
        locked.max_local_motion_ = 0;
        Check(
            !Kernel::UnfoldRegions(map, geometry, locked) && map.points_ == original,
            "locked fold was unfolded");
        RepairDetails details;
        Check(
            !Kernel::Separate(map, geometry, locked, false, details) && original == map.points_,
            "motion budget ignored");
        Check(
            !Kernel::UnfoldRegions(map, geometry, {}) && map.polygons_.size() == 2,
            "a diagonal cannot separate coplanar overlapping panels");

        if (count == 1) {
            Options movable;
            movable.max_local_motion_ = 2;
            Check(
                Kernel::Separate(map, geometry, movable, false, details) &&
                    details.moved_vertices_ == 1 && geometry.pairs_.empty(),
                "single corner clearance");
        }
    }
}

#ifdef TS_HAS_SOUP_ASSIST
/**
 * @brief Combines one-call constraints and persistent selections, including ambiguous boundaries.
 */
void GuidedCases() {
    Points points;
    Faces  faces;
    Box(points, faces, {}, 1, true);
    Box(points, faces, {3, 0, 0}, 1, true);
    auto       mesh     = Pack(points, faces);
    const auto original = mesh;
    Session    session(mesh);
    const auto nan = std::numeric_limits<float>::quiet_NaN();
    Check(
        !session.MarkSolid(UINT32_MAX) && !session.MarkCavity(UINT32_MAX) &&
            !session.ProtectRegion(UINT32_MAX) && !session.ProtectFace(UINT32_MAX) &&
            !session.SetPeak({0, 0, 1}) && !session.SetPeak(0, {0, nan, 1}) &&
            !session.CapBoundary() && !session.CapBoundary(2) && !session.BridgeBoundaries() &&
            !session.KeepSolid({0, 0, nan}) && !session.KeepVoid({nan, 1, 2}) &&
            !session.Preview().IsValid(),
        "ambiguous or invalid selection");
    session.Clear();
    Check(
        session.BridgeBoundaries(0, 1) && session.BridgeBoundaries(0, 1) &&
            !session.Preview().IsValid() && !session.Commit(),
        "bridge across separate solids");
    session.Clear();
    Check(
        session.ProtectFace(0) && session.KeepSolid({.5, .5, .5}) &&
            session.SetPeak(0, {.5, .5, 1.25}),
        "select first roof");
    const Loop                      locked{5};
    const std::array<glm::dvec3, 1> inside{{{3.5, .5, .5}}};
    const std::array<glm::dvec3, 1> outside{{{2, .5, .5}}};
    Options                         limits;
    limits.protected_faces_ = locked;
    limits.solid_samples_   = inside;
    limits.void_samples_    = outside;
    const auto preview      = session.Preview({}, limits);
    Check(
        preview.IsValid() && session.Commit(preview) && Inspect(mesh).IsClean() &&
            mesh.VerticesCount() == 17 && mesh.FacesCount() == 15 && session.Undo() &&
            std::ranges::equal(original.Vertices().View(), mesh.Vertices().View()) &&
            session.Redo() && Inspect(mesh).IsClean(),
        "partial manual closure and history");

    faces.push_back({});
    faces.push_back({1, 1, 2});
    auto        empty = Pack(points, faces);
    Session     selection(empty);
    const auto& analysis = selection.Analyze();
    Check(
        analysis.report_.HasDegeneracies() && std::ranges::any_of(
                                                  analysis.regions_,
                                                  [](const auto& region) {
                                                      return region.faces_ == Loop{10} &&
                                                             region.vertices_.empty();
                                                  }),
        "empty face region");
}
#endif

/**
 * @brief Generates damaged compact meshes without assuming every corruption is repairable.
 * @param seed Replay id for components, winding changes and mutations.
 * @return A compact mesh with one or more intentional defects.
 */
Soup Mutate(uint32_t seed) {
    std::mt19937 random(seed);
    Points       points;
    Faces        faces;
    const auto   size = 1.f + float(seed % 100003) / 131072.f;
    Box(points, faces, {}, size);
    if (seed % 3) {
        const auto step = size * (seed % 3 == 1 ? .5f : 1.f);
        Box(points, faces, {step, step, seed % 2 ? step : 0.f}, size);
    }
    const auto mutations = 1 + random() % 6;
    for (unsigned i = 0; i < mutations; ++i) {
        auto&      ring = faces[random() % faces.size()];
        const auto id   = uint32_t(random() % points.size());
        if (ring.empty()) {
            ring.push_back(id);
        }
        const auto slot   = random() % ring.size();
        const auto vertex = ring[slot];
        switch (random() % 12) {
        case 0:  std::ranges::reverse(ring); break;
        case 1:  ring.erase(ring.begin() + slot); break;
        case 2:  ring[slot] = id; break;
        case 3:  ring.insert(ring.begin() + slot, {vertex, id}); break;
        case 4:  faces.push_back(ring); break;
        case 5:  faces.push_back({id, vertex, uint32_t(random() % points.size())}); break;
        case 6:  points[id][random() % 3] += float(int(random() % 5) - 2) * size * .125f; break;
        case 7:  points[id] = points[vertex]; break;
        case 8:  std::swap(ring[slot], ring[(slot + 1) % ring.size()]); break;
        case 9:  faces.push_back({}); break;
        case 10: ring.clear(); break;
        default: {
            auto       sample = points[vertex];
            const auto axis   = random() % 3;
            sample[axis]      = std::nextafter(sample[axis], 2.f);
            ring.insert(ring.begin() + slot, uint32_t(points.size()));
            points.push_back(sample);
            break;
        }
        }
    }
    return Pack(points, faces);
}

/**
 * @brief Audits every accepted mesh and rejects any mutation of a failed transaction.
 * @param first First replay id.
 * @param count Number of independent perturbations per strategy.
 */
void MutationSweep(uint32_t first, uint32_t count) {
    for (auto strategy : {RepairStrategy::POLYGONS, RepairStrategy::TRIANGLES}) {
        Pipeline pipeline;
        pipeline.strategy_ = strategy;

        size_t                                                  accepted = 0;
        std::array<size_t, size_t(RepairError::DEGENERATE) + 1> reasons{};
        for (uint32_t index = 0; index < count; ++index) {
            const auto  seed     = first + index;
            const auto  original = Mutate(seed);
            auto        mesh     = original;
            const auto* points   = mesh.Vertices().Data();
            const auto* indices  = mesh.FacesIndices().Data();
            Report      report;
            try {
#ifdef TS_HAS_SOUP_ASSIST
                /*
                 * Recheck the assist index on the damaged input before normalization.
                 * Every selectable boundary must close using distinct measured edges.
                 */
                if (strategy == RepairStrategy::POLYGONS) {
                    const Analysis index(mesh);
                    for (const auto& ring : index.boundaries_) {
                        Check(ring.size() >= 3, "short selectable boundary");
                        auto previous = ring.back();
                        for (auto vertex : ring) {
                            Check(index.HasEdge(previous, vertex), "missing selected edge");
                            previous = vertex;
                        }
                    }
                }
#endif
                if (!pipeline.Run(mesh, {}, &report)) {
                    ++reasons.at(size_t(report.repair_error_));
                    Check(
                        !report.details_.committed_ && report.repair_error_ != RepairError::NONE &&
                            points == mesh.Vertices().Data() &&
                            indices == mesh.FacesIndices().Data() &&
                            std::ranges::equal(
                                original.Vertices().View(), mesh.Vertices().View()) &&
                            std::ranges::equal(
                                original.FacesIndices().View(), mesh.FacesIndices().View()) &&
                            std::ranges::equal(
                                original.FacesVerticesCount().View(),
                                mesh.FacesVerticesCount().View()),
                        "failed mutation was published");
                    continue;
                }
                ++accepted;
                std::vector<Edge> edges;
                Loop              faces;
                Check(
                    report.IsClean() && mesh.Check() && mesh.IsManifoldSurface(true) &&
                        Inspect(mesh).IsClean() &&
                        CheckSelfIntersections(mesh) == IntersectionStatus::CLEAR &&
                        FindDegeneracies(mesh, edges, faces) && edges.empty() && faces.empty(),
                    "invalid mutation output");
                const auto* stable = mesh.FacesIndices().Data();
                Check(
                    pipeline.Run(mesh, {}, &report) && report.IsClean() &&
                        !report.details_.committed_ && mesh.FacesIndices().Data() == stable,
                    "unstable second repair");
            } catch (const std::exception& error) {
                std::cerr << "mutation seed=" << seed << " strategy=" << int(strategy) << " "
                          << error.what() << '\n';
                throw;
            }
        }
        std::cout << "strategy=" << int(strategy) << " first=" << first << " count=" << count
                  << " accepted=" << accepted << " rejected=" << count - accepted;
        for (size_t reason = 1; reason < reasons.size(); ++reason) {
            std::cout << " error_" << reason << "=" << reasons[reason];
        }
        std::cout << '\n';
    }
}

/**
 * @brief Ensures invalid cut provenance cannot manufacture interpolated colors on a cap.
 */
void AttributeGuards() {
    Points points;
    Faces  faces;
    Box(points, faces, {}, 1, true);
    for (bool vertex : {false, true}) {
        auto mesh = Pack(points, faces, true);
        if (vertex) {
            mesh.CalcVerticesNormal();
            mesh.FacesNormal().Clear();
        } else {
            mesh.CalcFacesNormal();
        }
        Check(
            Repair(mesh) && Inspect(mesh).IsClean() && mesh.HasVerticesNormal() == vertex &&
                mesh.HasFacesNormal() != vertex && !mesh.HasUV() &&
                std::ranges::equal(mesh.VerticesColor().View(), points),
            "attribute layer changed");
    }

    const auto input = Pack(points, faces, true);
    for (unsigned trial = 0; trial < 4; ++trial) {
        Report             scan;
        Kernel::PolygonMap map;
        Check(map.Build(input, scan, {}), "cap source");
        map.points_.emplace_back(.5f, .5f, 1);
        map.source_vertices_.push_back(UINT32_MAX);
        for (uint32_t i = 0; i < 4; ++i) {
            map.polygons_.push_back({
                UINT32_MAX, {4 + i, 4 + (i + 1) % 4, 8}
            });
        }
        if (trial == 1) {
            map.cap_samples_[8] = {4, 5, 8};
        } else if (trial == 2) {
            map.cap_samples_[8] = {4, 4, 5};
        } else if (trial == 3) {
            map.cap_samples_[8] = {4, 5, 6};
        }
        Soup   target;
        Report changes;
        Check(map.Pack(input, target, changes) == (trial == 3), "cap attribute provenance");
        if (trial == 3) {
            Check(
                Inspect(target).IsClean() &&
                    std::ranges::equal(target.Vertices().View(), target.VerticesColor().View()),
                "cap color interpolation");
        }
    }
}

/**
 * @brief Requires each stage to reject unusable boundaries before the next stage runs.
 */
void InvalidFragments() {
    using Kernel::Ring;
    for (const auto& pieces : std::vector<std::vector<Ring>>{
             {{0, 1}},
             {{0, 1, 2}, {2, 1, 0}},
             {{0, 1, 2}, {0, 1, 3}},
             {{0, 1, 2}, {0, 3, 4}},
             {{0, 1, 2}, {3, 4, 5}}
    }) {
        Check(Kernel::TracePerimeter(pieces).empty(), "invalid polygon perimeter");
    }
    Points points;
    Faces  faces;
    Box(points, faces);
    const auto         source = Pack(points, faces);
    Kernel::PolygonMap map;
    Report             scan;
    Check(map.Build(source, scan, {}), "fragment source");
    map.polygons_[0].ring_.resize(2);
    Soup             target;
    Report           changes;
    Kernel::Geometry geometry;
    Check(
        !map.Pack(source, target, changes) && !geometry.Build(map, scan) &&
            !Kernel::SplitFragments(map),
        "collapsed fragment survived a stage");

    Check(!Kernel::CollapseCuts(map, map.points_.size(), changes.details_), "invalid cut size");

    Kernel::PolygonMap patch;
    Check(patch.Build(source, scan, {}), "triangle patch");
    patch.polygons_.push_back({
        UINT32_MAX, {0, 1, 2}
    });
    patch.polygons_.push_back({
        UINT32_MAX, {0, 1, 3}
    });
    Check(!Kernel::FillPatches(patch), "competing directed sides");

    /*
     * A conflicting forward edge can also be discovered after a valid ear was chosen.
     */
    patch.polygons_.clear();
    patch.polygons_.push_back({
        0, {1, 0, 4}
    });
    patch.polygons_.push_back({
        1, {2, 1, 5}
    });
    patch.polygons_.push_back({
        2, {0, 1, 6}
    });
    patch.polygons_.push_back({
        UINT32_MAX, {0, 1, 2, 3}
    });
    Check(!Kernel::FillPatches(patch), "colliding ear escaped the front index");

    /*
     * Opposite copies of three independent panels meet on a common side.
     * No unique wall can be deleted from this junction.
     */
    const auto panels = Pack(
        points,
        {
            {0, 1, 2},
            {2, 1, 0},
            {0, 1, 4},
            {4, 1, 0},
            {0, 1, 6},
            {6, 1, 0}
    });
    const auto junction = Inspect(panels);
    Check(
        !junction.non_manifold_edges_.empty() && junction.duplicate_faces_.size() == 3 &&
            !junction.IsClean(),
        "ambiguous three-way partition lost a panel");
    Kernel::Junctions junctions;
    Ring              tiny{0, 1, 2};
    map.length_ = 3;
    Check(!junctions.Collect(map, tiny), "unmeasurable boundary treated as a crack");

    Kernel::PolygonMap empty;
    const auto         line = Pack(
        points,
        {
            {1, 2},
            {3, 2}
    });
    Kernel::Ring  parents;
    RepairDetails report;
    Check(
        !Kernel::Triangulate(line, target, parents, empty, report) && parents.empty(),
        "empty triangulation accepted");
    Check(!Kernel::WithinEnvelope(line, source, 1.), "unmeasurable envelope");

    Kernel::PolygonMap retraced;
    retraced.corners_ = {0, 1};
    Check(retraced.TrimSpurs(Loop{1, 2}, 0, 0) == 0, "two-corner retrace");
    retraced.corners_ = {0, 1, 2, 3, 4};
    Check(
        retraced.TrimSpurs(Loop{0, 1, 2, 3, 0}, 0, 0) == 1 && retraced.corners_.size() == 4,
        "cyclic terminal repeat");
}

/**
 * @brief Separates a touching corner without moving any protected vertex.
 */
void LockedContact() {
    Points points;
    Faces  faces;
    Box(points, faces);
    Box(points, faces, {1, 1, 1}, 1, true);
    auto       input = Pack(points, faces);
    const Loop lock{0, 1, 2, 3, 4, 5};
    Options    limits;
    limits.protected_faces_ = lock;
    Report result;
    Check(
        Repair(input, limits, &result) && result.IsClean() && result.details_.moved_vertices_ > 0 &&
            std::ranges::equal(input.Vertices().View().first(8), std::span(points).first(8)),
        "locked contact moved");

    points.resize(8);
    faces.resize(6);
    auto& wall = faces[1];
    points.push_back({1.e-8f, 0, 0});
    wall.insert(wall.begin() + 1, 8);
    const Loop lockedBase{0};
    limits.protected_faces_ = lockedBase;
    auto shortEdge          = Pack(points, faces);
    Check(
        Repair(shortEdge, limits, &result) && result.IsClean() && result.changed_faces_ == Loop{1},
        "locked short edge");

    Kernel::PolygonMap moved;
    Report             scan;
    Check(moved.Build(shortEdge, scan, {}), "motion source");
    moved.points_[0].x += .1f;
    RepairDetails motion;
    Check(
        !Kernel::PreservesFeatures(shortEdge, moved, {}, motion, nullptr) &&
            motion.max_local_motion_ > .01,
        "drift across a surviving edge");
}

/**
 * @brief Tests ambiguous nesting where an inner shell has two intersecting candidate parents.
 */
void ConflictingShells() {
    Points points;
    Faces  faces;
    Box(points, faces, {}, 4);
    Box(points, faces, {1, 1, 1}, 4);
    Box(points, faces, {2, 2, 2}, 1);
    auto nested = Pack(points, faces);
    Check(!Inspect(nested).intersections_.empty(), "missing parent overlap");
    Reject(nested, {});

    points.clear();
    faces.clear();
    Box(points, faces, {}, 6);
    Box(points, faces, {1, 1, 1}, 2);
    Box(points, faces, {2, 2, 2}, 2);
    auto       children = Pack(points, faces);
    const Loop positive{6, 12};
    Options    limits;
    limits.solid_faces_ = positive;
    Reject(children, {}, limits);
    for (const auto& cavities : Faces{
             {6, 12},
             {7, 13},
             {6, 6, 12}
    }) {
        limits.cavity_faces_ = cavities;
        Check(
            Reject(children, {}, limits).repair_error_ == RepairError::AMBIGUOUS_MATERIAL,
            "incompatible material hints");
    }
    const Loop inner{12, 12};
    const Loop outer{6};
    limits.solid_faces_  = outer;
    limits.cavity_faces_ = inner;
    Kernel::PolygonMap map;
    Kernel::Geometry   geometry;
    Kernel::Material   material;
    Report             scan;
    Check(
        map.Build(children, scan, {}) && geometry.Build(map, scan, Kernel::ContactQuery::PAIRS),
        "nested material source");
    map.polygons_[7].owner_ = UINT32_MAX;
    Check(
        material.Build(geometry, map, limits, scan.details_) && material.IsCavity(2) &&
            !material.IsCavity(1),
        "duplicate matching material hints");
    geometry.volumes_[1] = std::numeric_limits<double>::quiet_NaN();
    Check(!material.Build(geometry, map, limits, scan.details_), "undefined nested shell volume");
}

/**
 * @brief Rejects fragments whose source triangle or projected polygon cannot supply color.
 */
void UnmeasuredCorners() {
    Points points{
        {0, 0, 0},
        {1, 0, 0},
        {2, 0, 0},
        {3, 0, 0}
    };
    for (const auto& loop : Faces{
             {0, 1, 2},
             {0, 1, 2, 3}
    }) {
        const auto         source = Pack(points, {loop}, true);
        Kernel::PolygonMap map;
        Report             scan;
        Check(map.Build(source, scan, {}), "linear attribute source");
        const auto tip = uint32_t(map.points_.size());
        map.points_.emplace_back(.5f, .5f, 0);
        map.source_vertices_.push_back(UINT32_MAX);
        map.polygons_[0].ring_ = {0, 1, tip};
        Soup   target;
        Report changes;
        Check(!map.Pack(source, target, changes), "interpolation from a zero area parent");

        /*
         * A measured partner vertex that is absent from the owning chart still needs a valid
         * projection.
         */
        auto measured = points;
        measured.emplace_back(.5f, .5f, 0);
        const auto         chart = Pack(measured, {loop}, false, true);
        Kernel::PolygonMap seam;
        Report             chartScan;
        Check(seam.Build(chart, chartScan, {}), "linear UV parent");
        seam.polygons_[0].ring_ = {0, 1, uint32_t(measured.size() - 1)};
        Soup   chartTarget;
        Report chartChanges;
        Check(
            !seam.Pack(chart, chartTarget, chartChanges),
            "isolated source id used as a compact id");
        seam.polygons_[0].ring_.back() = uint32_t(seam.points_.size());
        seam.points_.push_back(measured.back());
        Check(!seam.Pack(chart, chartTarget, chartChanges), "missing UV source mapping");
        seam.source_vertices_.push_back(uint32_t(measured.size()));
        Check(!seam.Pack(chart, chartTarget, chartChanges), "out-of-range UV source mapping");
        seam.source_vertices_.back() = uint32_t(measured.size() - 1);
        Check(!seam.Pack(chart, chartTarget, chartChanges), "undefined UV projection");
    }

    /*
     * A thin but noncollinear component must survive as an explicit refusal
     * instead of disappearing under an absolute area setting.
     */
    points.push_back({1, .001f, 0});
    auto sliver = Pack(
        points,
        {
            {0, 2, 4}
    });
    Options limits;
    limits.minimum_area_ = .01;
    Reject(sliver, {}, limits);
}

/**
 * @brief Checks corrupt parent ranges and missing corners after private patch assembly.
 */
void MalformedParents() {
    Points points;
    Faces  faces;
    Box(points, faces);
    const auto         source = Pack(points, faces);
    Kernel::PolygonMap map;
    Report             scan;
    Check(map.Build(source, scan, {}), "diagonal input");
    map.polygons_.resize(2);
    auto& first  = map.polygons_.front();
    auto& other  = map.polygons_.back();
    other.owner_ = uint32_t(map.source_faces_.size());
    Soup   target;
    Report changes;
    Check(!map.Pack(source, target, changes), "unmapped face owner");
    other.owner_ = first.owner_;
    first.ring_  = {0, 1, 2};
    other.ring_  = {0, 1, 4};
    Check(!Kernel::RestoreDiagonals(source, map), "foreign vertex replaced original corner");
    other.ring_ = {0, 1, 2};
    Check(!Kernel::RestoreDiagonals(source, map), "missing fourth original vertex");
    other.ring_    = {0, 2, 3};
    map.points_[1] = {.5f, 0, 0};
    map.points_[2] = {.75f, 0, 0};
    map.points_[3] = {1, 0, 0};
    Check(!Kernel::StabilizeSource(map, map.polygons_), "collinear patch accepted");

    /*
     * A repeated triangle must not change the unused part of the map.
     */
    first.owner_ = UINT32_MAX;
    Check(!Kernel::StabilizeSource(map, std::span(map.polygons_).first(1)), "orphan triangle");
}

/**
 * @brief Distinguishes finite source coordinates from unrepresentable clearance steps.
 */
void ClearanceLimits() {
    Points points;
    Faces  faces;
    Box(points, faces);
    Kernel::PolygonMap map;
    Report             scan;
    Check(map.Build(Pack(points, faces), scan, {}), "clearance input");
    Kernel::Geometry geometry;
    RepairDetails    details;

    /*
     * Float spacing at this translation triggers the strip path without overflowing.
     */
    for (auto& point : map.points_) {
        point.x += 1024;
    }
    map.length_                      = 1.e-7;
    const auto                before = map.points_;
    const std::vector<double> spacing(points.size(), 1.);
    for (unsigned stride : {1u, 2u}) {
        std::vector<bool>                               mask(points.size());
        std::vector<std::pair<uint32_t, Kernel::Point>> offsets;
        for (size_t i = 0; i < 4; i += stride) {
            const auto id = map.polygons_.front().ring_[i];
            mask[id]      = true;
            offsets.emplace_back(id, Kernel::Point(1, 0, 0));
        }
        Check(
            !Kernel::RefineFans(map, geometry, {}, false, mask, offsets, spacing, details) &&
                map.points_ == before && !details.moved_vertices_,
            "a fully selected ring or two separate runs cannot form a single strip");
    }

    /*
     * An unrelated collapsed ring prevents every triangular trial from committing.
     */
    map.polygons_.push_back({
        UINT32_MAX, {4, 5}
    });
    std::vector<bool> single(points.size());
    single[0] = true;
    const std::array<std::pair<uint32_t, Kernel::Point>, 1> motion{{{0, {1, 0, 0}}}};
    Check(
        !Kernel::RefineFans(map, geometry, {}, true, single, motion, spacing, details) &&
            map.points_ == before && !details.moved_vertices_,
        "failed triangulation published a shifted fan");
    map.polygons_.pop_back();
    map.points_[0].x           = std::numeric_limits<float>::max();
    const auto        original = map.points_;
    std::vector<bool> marked(points.size());
    marked[0] = true;
    const std::vector<double>                               lengths(points.size(), 1.);
    const std::array<std::pair<uint32_t, Kernel::Point>, 1> shifts{{{0, {1, 0, 0}}}};
    Check(
        !Kernel::RefineFans(map, geometry, {}, false, marked, shifts, lengths, details) &&
            map.points_ == original,
        "overflowed coordinate shift");
}

#ifdef TS_HAS_SOUP_ASSIST
/**
 * @brief Validates the full boundary identity after a provisional closure changes the rim.
 */
void StaleSelections() {
    Points points;
    Faces  faces;
    Box(points, faces, {}, 1, true);
    const auto  source = Pack(points, faces);
    const Faces measured{
        {4, 5, 6, 7}
    };
    std::array<Kernel::Choice, 1> choices{};
    choices.front().closure_ = Kernel::Closure::CAP;

    for (const auto& changed : Faces{
             {4, 5, 6},
             {4, 6, 5, 7},
             {0, 1, 2, 3}
    }) {
        Kernel::PolygonMap map;
        Report             scan;
        Check(map.Build(source, scan, {}), "changed boundary input");
        const auto start = map.polygons_.size();
        map.polygons_.push_back({UINT32_MAX, Kernel::Ring(changed.begin(), changed.end())});
        RepairDetails details;
        details.inferred_rims_.push_back(changed);
        Kernel::Guidance selected;
        selected.boundaries_ = measured;
        selected.choices_    = choices;
        std::vector<Kernel::Polygon> patches;
        Check(
            !selected.Apply(map, start, details, patches) && patches.empty(), "stale rim accepted");
    }

    /*
     * A repeated provisional contour cannot satisfy a single user selection
     * twice, even when the second copy has a different start and direction.
     */
    Kernel::PolygonMap duplicate;
    Report             audit;
    Check(duplicate.Build(source, audit, {}), "duplicate rim input");
    const auto    first = duplicate.polygons_.size();
    RepairDetails repeated;
    repeated.inferred_rims_ = {
        {4, 5, 6, 7},
        {6, 5, 4, 7}
    };
    for (const auto& contour : repeated.inferred_rims_) {
        duplicate.polygons_.push_back({UINT32_MAX, Kernel::Ring(contour.begin(), contour.end())});
    }
    Kernel::Guidance request;
    request.boundaries_ = measured;
    request.choices_    = choices;
    std::vector<Kernel::Polygon> assigned;
    Check(
        !request.Apply(duplicate, first, repeated, assigned) && assigned.empty() &&
            duplicate.polygons_.size() == first + 2,
        "duplicate boundary consumed a cap");

    for (auto kind : {Kernel::Closure::PEAK, Kernel::Closure::CAP}) {
        Kernel::PolygonMap map;
        Report             scan;
        Check(map.Build(source, scan, {}), "flat rim input");
        for (unsigned i = 4; i < 8; ++i) {
            map.points_[i] = {float(i), 0, 0};
        }
        const auto start = map.polygons_.size();
        map.polygons_.push_back({
            UINT32_MAX, {4, 5, 6, 7}
        });
        RepairDetails details;
        details.inferred_rims_ = measured;
        Kernel::Guidance selected;
        selected.boundaries_     = measured;
        choices.front().closure_ = kind;
        selected.choices_        = choices;
        std::vector<Kernel::Polygon> patches;
        Check(!selected.Apply(map, start, details, patches), "flat selected rim accepted");
    }

    /*
     * The second shell cuts the explicitly selected lid. Automatic exterior
     * reconstruction may not silently replace the user's measured patch.
     */
    Box(points, faces, {.25f, .25f, .75f}, .5f);
    auto    mesh = Pack(points, faces);
    Session edit(mesh);
    Check(
        edit.CapBoundary() && !edit.Repair() && !edit.Undo() &&
            edit.LastPreview().Audit().preservation_failed_,
        "lost selected surface");
}
#endif

/**
 * @brief Checks a tube with a second, independent opening in a different component.
 */
void MultipleRims() {
    Points points;
    Faces  faces;
    Box(points, faces, {}, 3, true);
    Box(points, faces, {1, 1, 0}, 1, true);
    for (size_t i = 12; i < 16; ++i) {
        points[i].z = 3;
    }
    faces.erase(faces.begin() + 5);
    faces.erase(faces.begin());
    for (size_t i = 4; i < 8; ++i) {
        std::ranges::reverse(faces[i]);
    }
    for (uint32_t i = 0; i < 4; ++i) {
        const auto j = (i + 1) % 4;
        faces.push_back({i, i + 8, j + 8, j});
    }
    Box(points, faces, {5, 0, 0}, 1, true);
    for (auto strategy : {RepairStrategy::POLYGONS, RepairStrategy::TRIANGLES}) {
        auto     open = Pack(points, faces);
        Pipeline pipeline;
        pipeline.strategy_ = strategy;
        Options options;
        options.expected_shells_ = 2;
        options.expected_euler_  = 2;
        const std::array<glm::dvec3, 1> bore{{{1.5, 1.5, 1.5}}};
        options.void_samples_ = bore;
        Report result;
        Check(
            pipeline.Run(open, options, &result) && result.details_.bridged_rims_ == 1 &&
                Inspect(open).IsClean(),
            "bore and independent cap");
    }
}

/**
 * @brief A small solid in a reentrant corner is inside the bounds but outside its neighbor.
 */
void ReentrantMaterial() {
    const Points contour{
        {0, 0, 0},
        {4, 0, 0},
        {4, 1, 0},
        {1, 1, 0},
        {1, 4, 0},
        {0, 4, 0}
    };
    Points points = contour;
    Faces  faces{
         {5, 4, 3, 2,  1,  0},
         {6, 7, 8, 9, 10, 11}
    };
    for (uint32_t i = 0; i < 6; ++i) {
        points.push_back(contour[i] + glm::vec3{0, 0, 4});
        const auto next = (i + 1) % 6;
        faces.push_back({i, next, next + 6, i + 6});
    }
    Box(points, faces, {2, 2, 1}, 1);
    const auto         mesh = Pack(points, faces);
    Kernel::PolygonMap map;
    Kernel::Geometry   geometry;
    Kernel::Material   material;
    Report             scan;
    Check(
        map.Build(mesh, scan, {}) && geometry.Build(map, scan) &&
            material.Build(geometry, map, {}, scan.details_) && !material.nested_ &&
            Inspect(mesh).IsClean(),
        "bounding box mistaken for cavity");
}

/**
 * @brief Requires component selection to preserve closure diagonals on a single warped star.
 */
void WarpedStar() {
    for (unsigned n : {10u, 22u, 52u}) {
        Points points;
        Faces  faces;
        Loop   floor(n);
        for (uint32_t i = 0; i < n; ++i) {
            const double angle  = 2 * std::numbers::pi * i / n;
            const auto   radius = i % 2 ? .55 : 1.;
            points.emplace_back(radius * std::cos(angle), radius * std::sin(angle), 0);
            floor[n - 1 - i] = i;
        }
        faces.push_back(floor);
        for (uint32_t i = 0; i < n; ++i) {
            auto upper = points[i];
            upper.z    = 1.f + .003f * float((i * 7) % 13);
            points.push_back(upper);
            const auto j = (i + 1) % n;
            faces.push_back({i, j, j + n, i + n});
        }
        auto     full    = Pack(points, faces);
        auto     largest = full;
        Pipeline pipeline;
        pipeline.strategy_ = RepairStrategy::TRIANGLES;
        Report result;
        Check(pipeline.Run(full, {}, &result) && Inspect(full).IsClean(), "warped reference");
        pipeline.keep_largest_component_ = true;
        Check(
            pipeline.Run(largest, {}, &result) && Inspect(largest).IsClean() &&
                result.details_.discarded_components_ == 0 &&
                std::ranges::equal(full.Vertices().View(), largest.Vertices().View()) &&
                std::ranges::equal(full.FacesIndices().View(), largest.FacesIndices().View()),
            "component selection changed a warped lid");
    }
}

/**
 * @brief Bounds the planar arrangement produced by many cutters on one original face.
 */
void DenseCutters() {
    for (float height : {255.5f, 256.f}) {
        Points points;
        Faces  faces;
        Box(points, faces, {}, 256);
        /*
         * Distinct X and Y planes split a single large face into a quadratic
         * number of cells. Check both transverse and coplanar contacts.
         */
        for (unsigned i = 0; i < 72; ++i) {
            Box(points, faces, {2.f * i + 1, 2.f * i + 2, height});
        }
        auto       mesh   = Pack(points, faces);
        const auto failed = Reject(mesh, {});
        Check(
            failed.repair_error_ == RepairError::INTERSECTION && !failed.intersections_.empty(),
            "unbounded polygon arrangement");
    }
}

/**
 * @brief Rejects inconsistent optional attribute sizes, face offsets and partial buffers.
 */
void InvalidLayouts() {
    const auto reject = [](Soup mesh) {
        std::vector<Edge> edges;
        Loop              faces;
        Check(
            !FindDegeneracies(mesh, edges, faces) && !Inspect(mesh).valid_, "invalid input layout");
        Pipeline policy;
        policy.repair_degeneracies_ = false;
        Check(
            Reject(mesh, policy).repair_error_ == RepairError::INVALID_INPUT,
            "invalid source in check-only mode");
#ifdef TS_HAS_SOUP_ASSIST
        const Analysis analysis(mesh);
        Check(!analysis.HasEdge(0, 1), "invalid boundary index");
#endif
    };
    reject(Soup(1, 0, 0, 0, 0, 0, 0, 0, 0));

    /*
     * Corrupt exactly one constructor count at a time. The remaining fields
     * describe three vertices and one complete triangle.
     */
    for (size_t field : {1u, 2u, 3u, 4u, 6u, 8u, 9u}) {
        std::array<size_t, 10> sizes{3, 0, 0, 0, 0, 3, 0, 1, 0, 0};
        sizes[field] = 2;
        auto mesh    = std::apply([](auto... counts) { return Soup(counts...); }, sizes);
        std::ranges::fill(mesh.Vertices().View(), glm::vec3(0));
        mesh.FacesVerticesCount()[0] = 3;
        reject(std::move(mesh));
    }

    Soup ranges(3, 0, 0, 0, 0, 6, 2, 2, 0);
    std::ranges::fill(ranges.Vertices().View(), glm::vec3(0));
    std::ranges::fill(ranges.FacesVerticesCount().View(), 3u);
    ranges.FacesVerticesStart()[0] = 0;
    for (uint32_t start : {2u, 7u}) {
        ranges.FacesVerticesStart()[1] = start;
        reject(ranges);
    }

    Points points;
    Faces  faces;
    Box(points, faces);
    auto box       = Pack(points, faces);
    auto truncated = box;
    --truncated.FacesVerticesCount()[5];
    reject(truncated);
    Check(
        !Kernel::WithinEnvelope(box, truncated, .1) &&
            !Kernel::WithinEnvelope(box, box, std::numeric_limits<double>::max()),
        "invalid envelope");
    Options    invalid;
    const Loop absent{6};
    invalid.cavity_faces_ = absent;
    Check(Reject(box, {}, invalid).repair_error_ == RepairError::INVALID_INPUT, "missing cavity");

    Pipeline policy;
    policy.repair_degeneracies_ = false;
    Report report;
    Check(
        policy.Run(box, {}, &report) && report.IsClean() &&
            report.details_.degeneracies_.status_ == StageStatus::DISABLED &&
            !report.details_.committed_,
        "check-only mode edited a solid");
    auto duplicate = faces;
    duplicate.push_back(faces.front());
    Check(
        CheckSelfIntersections(Pack(points, duplicate)) == IntersectionStatus::INCOMPLETE,
        "unexamined duplicate");
    auto repeated = faces;
    repeated[0].push_back(repeated[0].back());
    Check(
        CheckSelfIntersections(Pack(points, repeated)) == IntersectionStatus::INCOMPLETE,
        "unexamined repeated corner");
    faces.resize(1);
    std::swap(faces[0][1], faces[0][2]);
    Box(points, faces, {3, 0, 0});
    Check(
        CheckSelfIntersections(Pack(points, faces)) == IntersectionStatus::INTERSECTING,
        "contact on a crossed original polygon");
    Check(
        CheckSelfIntersections(Pack(
            {
                {0, 0, 0},
                {1, 0, 0},
                {2, 0, 0}
    },
            {{0, 1, 2}})) == IntersectionStatus::INCOMPLETE,
        "unmeasured flat face");
    Kernel::FaceSplit clip;
    Kernel::Ring      triangles{1, 2, 3};
    clip.Split(points, Loop{0, 1}, triangles);
    Check(triangles.empty(), "stale triangles from a collapsed polygon");
}

#ifdef TS_HAS_SOUP_ASSIST
/**
 * @brief Proves that each independent buffer invalidates a preview after an external write.
 */
void StaleBuffers() {
    Points points;
    Faces  faces;
    Box(points, faces);
    const auto original = Pack(points, faces, true, true);

    /*
     * Each modification follows a fresh snapshot. A rejection must leave both
     * the caller's newer buffer and the empty undo history intact.
     */
    const auto altered = [&](auto change) {
        auto mesh = original;
        mesh.CalcVerticesNormal();
        mesh.CalcFacesNormal();
        Session    session(mesh);
        const auto snapshot = session.Preview();
        Check(snapshot.IsValid(), "preview before external edit");
        change(mesh);
        Check(
            !session.Commit(snapshot) && !session.Preview().IsValid() && !session.Undo(),
            "preview overwrote external changes");
    };
    altered([](Soup& mesh) { mesh.Vertices()[0].z += .25f; });
    altered([](Soup& mesh) { mesh.VerticesNormal()[0].x += .25f; });
    altered([](Soup& mesh) { mesh.VerticesColor()[0].z += .25f; });
    altered([](Soup& mesh) { mesh.VerticesUv()[0].x += .25f; });
    altered([](Soup& mesh) { mesh.FacesNormal()[0].x += .25f; });
    altered([](Soup& mesh) { mesh.FacesIndices()[0] = 1; });
    altered([](Soup& mesh) { --mesh.FacesVerticesCount()[0]; });
    altered([](Soup& mesh) { mesh.ResizeLooseEdges(1); });
    altered([](Soup& mesh) { mesh.VerticesColor().Clear(); });
    altered([](Soup& mesh) { mesh.VerticesUv().Clear(); });

    /*
     * Compaction changes just the upper endpoint's id. The edge has to be
     * matched by its two positions and remain protected after undo and redo.
     */
    points.insert(points.begin() + 4, glm::vec3(2, 2, 2));
    for (auto& face : faces) {
        for (auto& vertex : face) {
            if (vertex >= 4) {
                ++vertex;
            }
        }
    }
    auto    compact = Pack(points, faces);
    Session selection(compact);
    Check(
        selection.ProtectEdge(0, 5) && selection.Repair() && compact.VerticesCount() == 8 &&
            selection.Undo() && compact.VerticesCount() == 9 && selection.Redo() &&
            compact.VerticesCount() == 8 && Inspect(compact).IsClean(),
        "renumbered protected edge");

    auto    mesh = original;
    Session a(mesh), b(mesh);
    Check(!a.LastPreview().Audit().IsClean(), "unused preview");
    const Loop protectedFaces{0};
    Options    limits;
    limits.protected_faces_ = protectedFaces;
    Check(a.ProtectEdge(0, 1) && a.ProtectEdge(6, 7), "opposite side selection");
    const auto first  = a.Preview({}, limits);
    const auto second = b.Preview();
    Check(
        first.IsValid() && second.IsValid() && !a.Commit(second) && a.Commit(first),
        "foreign session token");
    mesh.Vertices()[0] = mesh.Vertices()[1];
    Session collapsed(mesh);
    Check(!collapsed.ProtectEdge(0, 1), "zero-length feature");
}

/**
 * @brief Checks bridge ownership conflicts and both directions of a deferred selection.
 */
void BoundaryChoices() {
    Points points;
    Faces  faces;
    Box(points, faces, {}, 1, true);
    Box(points, faces, {2, 0, 0}, 2, true);
    auto    mesh = Pack(points, faces);
    Session session(mesh);
    Check(
        session.CapBoundary(1) && session.Repair() && Inspect(mesh).IsClean() &&
            mesh.FacesCount() == 12 && session.Undo() && mesh.FacesCount() == 10,
        "late cap overwrote an earlier automatic closure");
    session.Clear();
    Check(session.BridgeBoundaries() && !session.CapBoundary(1), "bridge parent reused");
    session.Clear();
    Check(!session.BridgeBoundaries(2, 0), "outer range");
    session.Clear();
    Check(session.CapBoundary(1) && !session.BridgeBoundaries(1, 0), "outer cap conflict");
    session.Clear();
    Check(session.CapBoundary(0) && !session.BridgeBoundaries(1, 0), "inner cap conflict");
    session.Clear();
    Check(
        session.DeferBoundary(0) && session.DeferBoundary(1) && session.BridgeBoundaries(1, 0) &&
            !session.BridgeBoundaries(0, 0),
        "deferred bridge override");
}
#endif

/**
 * @brief Exercises all stage toggles against identical raw inputs, including destructive opt-in.
 * @param count Number of replay ids per policy.
 */
void PolicyMatrix(unsigned count) {
    size_t accepted = 0;
    for (unsigned seed = 0; seed < count; ++seed) {
        const auto        original = Mutate(seed);
        std::vector<Edge> edges;
        Loop              faces;
        const bool        measured   = FindDegeneracies(original, edges, faces);
        const bool        degenerate = !faces.empty() || !edges.empty();

        /*
         * Low bits select cleanup, incidence, closure and intersection edits.
         * Each sixteen-case block uses the same input with native polygons,
         * all triangles, then triangles with explicit component removal.
         */
        for (unsigned mode = 0; mode < 48; ++mode) {
            Pipeline policy;
            policy.strategy_ = mode < 16 ? RepairStrategy::POLYGONS : RepairStrategy::TRIANGLES;
            policy.keep_largest_component_    = mode >= 32;
            policy.repair_degeneracies_       = mode & 1;
            policy.repair_manifold_           = mode & 2;
            policy.repair_watertight_         = mode & 4;
            policy.repair_self_intersections_ = mode & 8;
            const auto check                  = [&](bool valid, const char* message) {
                if (!valid) {
                    std::cerr << "policy=" << mode << " seed=" << seed << '\n';
                    throw std::runtime_error(message);
                }
            };
            auto        mesh      = original;
            const auto* positions = mesh.Vertices().Data();
            const auto* indices   = mesh.FacesIndices().Data();
            Report      report;
            const bool  valid = policy.Run(mesh, {}, &report);
            if (!policy.repair_degeneracies_ && measured && degenerate) {
                check(
                    !valid && report.repair_error_ == RepairError::DEGENERATE,
                    "disabled cleanup bypassed during conversion");
            }
            if (!valid) {
                check(
                    !report.details_.committed_ && report.repair_error_ != RepairError::NONE &&
                        positions == mesh.Vertices().Data() &&
                        indices == mesh.FacesIndices().Data() &&
                        std::ranges::equal(original.Vertices().View(), mesh.Vertices().View()) &&
                        std::ranges::equal(
                            original.FacesIndices().View(), mesh.FacesIndices().View()) &&
                        std::ranges::equal(
                            original.FacesVerticesCount().View(), mesh.FacesVerticesCount().View()),
                    "partial policy wrote a rejected mesh");
                continue;
            }
            ++accepted;
            const auto& details = report.details_;
            check(
                report.IsClean() && Inspect(mesh).IsClean() && mesh.Check() &&
                    mesh.IsManifoldSurface(true) &&
                    CheckSelfIntersections(mesh) == IntersectionStatus::CLEAR,
                "partial policy published an invalid mesh");
            check(
                (policy.repair_manifold_ || details.manifold_.status_ == StageStatus::DISABLED) &&
                    (policy.repair_watertight_ ||
                     details.watertight_.status_ == StageStatus::DISABLED) &&
                    (policy.repair_degeneracies_ ||
                     details.degeneracies_.status_ == StageStatus::DISABLED) &&
                    (policy.repair_self_intersections_ ||
                     details.self_intersections_.status_ == StageStatus::DISABLED),
                "disabled stage reported edits");
            check(
                mode < 16 || std::ranges::all_of(
                                 mesh.FacesVerticesCount().View(), [](auto n) { return n == 3; }),
                "triangle policy retained n-gons");
            const auto* published = mesh.FacesIndices().Data();
            check(
                Repair(mesh, {}, &report) && !report.details_.committed_ &&
                    mesh.FacesIndices().Data() == published,
                "second cleanup modified the published mesh");
        }
    }
    std::cout << "policies=48 inputs=" << count << " accepted=" << accepted
              << " rejected=" << 48 * count - accepted << '\n';
}

/**
 * @brief Requires face offsets, disjoint texture charts and pure vertex UVs to survive edits.
 */
void PaddedCharts() {
    Points points;
    Faces  faces;
    Box(points, faces);
    Soup mesh(8, 0, 0, 0, 0, 30, 6, 6, 30);
    std::ranges::copy(points, mesh.Vertices().Data());
    std::ranges::fill(mesh.FacesIndices().View(), UINT32_MAX);
    std::ranges::fill(mesh.FacesVerticesUv().View(), glm::vec2(-1));
    for (uint32_t f = 0; f < 6; ++f) {
        const auto first             = 5 * f + 1;
        mesh.FacesVerticesStart()[f] = first;
        mesh.FacesVerticesCount()[f] = 4;
        for (unsigned j = 0; j < 4; ++j) {
            auto v                            = faces[f][j];
            mesh.FacesIndices()[first + j]    = v;
            mesh.FacesVerticesUv()[first + j] = {float(v), float(f)};
        }
    }
    Check(Inspect(mesh).IsClean(), "valid padded chart rejected");
#ifdef TS_HAS_SOUP_ASSIST
    Session session(mesh);
    Check(session.ProtectEdge(0, 3) && session.ProtectEdge(3, 7), "padded protections");
    const auto preview = session.Preview();
    Check(preview.IsValid(), "padded preview");
    ++mesh.FacesVerticesStart()[2];
    Check(!session.Commit(preview), "stale corner offsets");
    --mesh.FacesVerticesStart()[2];
    mesh.FacesVerticesUv()[1].x += 1;
    Check(!session.Preview().IsValid(), "stale UV layer");
    mesh.FacesVerticesUv()[1].x -= 1;
#endif
    std::swap(mesh.FacesIndices()[2], mesh.FacesIndices()[4]);
    std::swap(mesh.FacesVerticesUv()[2], mesh.FacesVerticesUv()[4]);
    Report report;
    Check(
        Repair(mesh, {}, &report) && Inspect(mesh).IsClean() && report.details_.flipped_faces_ > 0,
        "padded winding");
    for (size_t i = 0; i < mesh.FacesIndices().Count(); ++i) {
        Check(mesh.FacesVerticesUv()[i].x == mesh.FacesIndices()[i], "padded UV shifted");
    }

    /*
     * A linear XY chart has an exact interpolation oracle. Check both a new
     * cap and generated intersection vertices without an input corner chart.
     */
    for (bool cut : {false, true}) {
        Points p;
        Faces  f;
        Box(p, f, {}, 1, !cut);
        if (cut) {
            Box(p, f, {.5f, .5f, .5f});
        }
        auto model = Pack(p, f, true, true);
        Check(
            Repair(model, {}, &report) && Inspect(model).IsClean() && model.HasVerticesUV() &&
                !model.HasFacesVerticesUV(),
            "redundant face chart for continuous vertex UV");
        for (size_t i = 0; i < model.FacesIndices().Count(); ++i) {
            const auto id        = model.FacesIndices()[i];
            const auto projected = glm::vec2(model.Vertices()[id]);
            Check(
                glm::distance(model.VerticesColor()[id], model.Vertices()[id]) < 1.e-6f &&
                    glm::distance(model.VerticesUv()[id], projected) < 1.e-6f,
                "projected vertex UV");
        }
    }
}

/**
 * @brief Tests unusable patches, folded contours and a cut returning to an earlier vertex.
 */
void RejectedPatches() {
    Kernel::Geometry   geometry;
    Kernel::PolygonMap map;
    Report             report;
    Check(
        !geometry.Build(map, report) && !Kernel::Seal(map, {}, true, report.details_) &&
            !Kernel::RepairDiagonals(map, geometry, {}) && !Kernel::StabilizeSource(map, {}),
        "empty patch produced edits");
    Check(
        !Kernel::RefineFans(map, geometry, {}, false, {}, {}, {}, report.details_),
        "empty fan clearance");
    Options limits;
    limits.contact_clearance_ = 0;
    Check(
        !Kernel::RefineFans(map, geometry, limits, false, {}, {}, {}, report.details_),
        "disabled fan clearance");
    const auto flat = Pack(
        Points(3, glm::vec3(0)),
        {
            {0, 1, 2}
    });
    Check(map.Build(flat, report, {}), "point collapse source");
    Kernel::Geometry collapsed;
    Check(
        !collapsed.Build(map, report) && !Kernel::Exterior(map, collapsed, {}, report.details_),
        "point shell exterior");
    Check(!Kernel::StabilizeSource(map, map.polygons_), "one triangle changed diagonal");
    map.polygons_[0].ring_ = {0, 0, 1};
    Check(!Kernel::Seal(map, {}, true, report.details_), "self edge entered closure");

    Points points;
    Faces  faces;
    Box(points, faces, {}, 1, true);
    auto               open = Pack(points, faces);
    Kernel::PolygonMap rim;
    Report             scan;
    Check(rim.Build(open, scan, {}), "stale closure source");
    scan.details_.cap_sizes_.push_back(4);
    Check(!Kernel::Seal(rim, {}, true, scan.details_), "stale cap metadata");
    for (unsigned retained : {0u, 1u}) {
        Kernel::PolygonMap cuts;
        cuts.points_ = points;
        cuts.points_.push_back(points[0]);
        cuts.polygons_.push_back({
            UINT32_MAX, {0, 8, 1, 2, 0, 3, 4}
        });
        Check(!Kernel::CollapseCuts(cuts, retained, scan.details_), "branched cut accepted");
    }

    /*
     * The six crossed corners have two disjoint sets of neighboring
     * boundary edges. Neither three-cycle spans the whole polygon.
     */
    Points cycles{
        {0, 0, 0},
        {1, 0, 0},
        {0, 1, 0},
        {3, 0, 0},
        {4, 0, 0},
        {3, 1, 0}
    };
    const auto separated = Pack(
        cycles,
        {
            {0, 3, 1, 4, 2, 5},
            {0, 1, 2},
            {3, 4, 5}
    });
    Soup output;
    Loop changed;
    Check(
        !Kernel::RestoreContours(separated, output, changed) && changed.empty(),
        "joined disconnected contour evidence");
}

/**
 * @brief Preserves feature locks and absolute tolerances when retrying a short-edge sample.
 */
void LockedSamples() {
    Points points;
    Faces  faces;
    Box(points, faces);
    points.emplace_back(1.e-8f, 0, 0);
    faces[1].insert(faces[1].begin() + 1, 8);
    const auto input  = Pack(points, faces);
    const auto report = Inspect(input);
    const Loop locked{1};
    Options    options;
    options.protected_faces_ = locked;
    Soup output;
    Check(
        !Kernel::SnapSamples(input, report, options, output) && !output.FacesCount(),
        "protected short edge merged");
    options.protected_faces_ = {};
    options.max_deviation_   = 1.e-10;
    Check(
        !Kernel::SnapSamples(input, report, options, output) && !output.FacesCount(),
        "short sample exceeded motion limit");
    output                   = input;
    output.FacesIndices()[4] = 4;
    Check(
        !Kernel::SnapSamples(input, report, {}, output) && output.FacesIndices()[5] == 8,
        "sample snapped onto a changed anchor");
    output = input;
    Check(
        Kernel::SnapSamples(input, report, {}, output) == 1 && output.FacesIndices()[5] == 0,
        "supported short sample was not restored");
}

/**
 * @brief Invalid or underconstrained hole choices must not create an inferred bridge.
 */
void RimChoices() {
    Kernel::PolygonMap map;
    map.points_ = {
        {0, 0, 0},
        {4, 0, 0},
        {4, 4, 0},
        {0, 4, 0},
        {1, 1, 0},
        {1, 2, 0},
        {2, 2, 0},
        {2, 1, 0}
    };
    map.polygons_.push_back({
        UINT32_MAX, {0, 1, 2, 3}
    });
    map.polygons_.push_back({
        UINT32_MAX, {4, 5, 6, 7}
    });
    const Kernel::Ring           child{1};
    std::vector<Kernel::Polygon> patches;
    Check(!Kernel::JoinSelected(map, 0, 0, {}, patches), "bridge without a selected hole");
    Check(
        Kernel::JoinSelected(map, 0, 0, child, patches) && patches.size() == 4,
        "square annular strip");
    patches.clear();
    std::ranges::reverse(map.polygons_[1].ring_);
    Check(!Kernel::JoinSelected(map, 0, 0, child, patches), "same-winding inner rim");
    std::ranges::reverse(map.polygons_[1].ring_);
    for (auto v : map.polygons_[1].ring_) {
        map.points_[v].x += 5;
    }
    Check(!Kernel::JoinSelected(map, 0, 0, child, patches), "outer ring did not contain inner rim");
    map.points_[4]         = {1, 1, 0};
    map.polygons_[1].ring_ = {4, 5, 6};
    Check(!Kernel::JoinSelected(map, 0, 0, child, patches), "crossing rim accepted");

    /*
     * Matching support at the start and across the gap is one folded
     * chart, not two independent profiles that can be connected.
     */
    for (const auto& owners : Faces{
             {0, 0, 1, 0, 0,          2},
             {0, 0, 1, 2, 2, UINT32_MAX}
    }) {
        Kernel::PolygonMap gap;
        gap.points_ = map.points_;
        for (uint32_t i = 0; i < 6; ++i) {
            if (owners[i] != UINT32_MAX) {
                gap.polygons_.push_back({
                    owners[i], {(i + 1) % 6, i, 6, 7}
                });
            }
        }
        const auto         firstCap = gap.polygons_.size();
        const Kernel::Ring contour{0, 1, 2, 3, 4, 5};
        gap.polygons_.push_back({UINT32_MAX, contour});
        Kernel::Ring  slots(8, UINT32_MAX);
        RepairDetails details;
        details.cap_sizes_.push_back(6);
        std::vector<Edge> sides;
        Kernel::RestoreProfiles(gap, firstCap, slots, sides, details);
        Check(
            gap.polygons_.size() == firstCap + 1 && gap.polygons_.back().ring_ == contour,
            "ambiguous supports changed the outline");
    }
}

/**
 * @brief Audits opposed, missing and already used diagonal partners on small patches.
 */
void DiagonalEligibility() {
    Points points{
        {0, 0, 0},
        {1, 0, 0},
        {1, 1, 0},
        {0, 1, 0}
    };
    Kernel::PolygonMap map;
    Report             scan;
    const auto         source = Pack(
        points,
        {
            {0, 1, 2},
            {2, 3, 0}
    });
    Check(map.Build(source, scan, {}), "two adjacent measured triangles");
    auto& a = map.polygons_[0];
    auto& b = map.polygons_[1];
    Check(!Kernel::StabilizePair(map, a, b), "healthy diagonal was changed");
    b.owner_ = UINT32_MAX;
    Check(!Kernel::StabilizePair(map, a, b), "cap used as a measured partner");
    b.owner_              = 1;
    map.paired_charts_[0] = 1;
    Check(!Kernel::StabilizePair(map, a, b), "borrowed twice from the same chart");

    /*
     * Rebuild the index after a winding reversal on one half of an open
     * patch. The two triangles overlap on the same side of their common edge.
     */
    b.owner_       = 0;
    b.ring_        = {2, 0, 3};
    map.points_[3] = {.7f, .2f, 0};
    Kernel::Geometry geometry;
    Check(
        geometry.Build(map, scan, Kernel::ContactQuery::PAIRS) && !geometry.pairs_.empty(),
        "missing coplanar overlap");
    Check(
        Kernel::RepairDiagonals(map, geometry, {}) == 0 && b.ring_ == Kernel::Ring{2, 0, 3},
        "flipped across equally directed sides");
    geometry.volumes_[0] = std::numeric_limits<double>::infinity();
    Check(!Kernel::Exterior(map, geometry, {}, scan.details_), "nonfinite contact volume");
    geometry.Orientation(scan);
    Check(scan.zero_volume_shells_ == Loop{0}, "nonfinite shell unreported");
}

#ifdef TS_HAS_SOUP_ASSIST
/**
 * @brief Combines a branched opening with independent simple rings and isolated points.
 */
void AmbiguousSelection() {
    Points points{
        { 0,  0, 0},
        { 1,  0, 0},
        { 0,  1, 0},
        {-1,  0, 0},
        { 0, -1, 0},
        { 8,  8, 8}
    };
    Faces faces{
        {0, 1, 2},
        {0, 3, 4}
    };
    Box(points, faces, {3, 0, 0}, 1, true);
    auto        mesh = Pack(points, faces);
    Session     session(mesh);
    const auto& index = session.Analyze();
    Check(
        index.boundaries_.size() == 1 && !session.CapBoundary() && !session.SetPeak({3.5f, .5f, 2}),
        "ignored competing branched rim");
    const auto orphan = std::ranges::find_if(
        index.regions_, [](const Region& region) { return region.faces_.empty(); });
    Check(
        orphan != index.regions_.end() &&
            !session.ProtectRegion(uint32_t(orphan - index.regions_.begin())),
        "protected an isolated vertex as a face");
    Box(points, faces, {5, 0, 0}, 1, true);
    auto    second = Pack(points, faces);
    Session both(second);
    Check(
        both.Analyze().boundaries_.size() == 2 && !both.BridgeBoundaries(),
        "silently joined a subset of openings");
    Kernel::Guidance   plan;
    Kernel::PolygonMap map;
    Kernel::Geometry   geometry;
    Check(!plan.Matches(map, geometry), "unselected coverage certified");
    Faces shortened{
        {0, 1}
    };
    const std::array<Kernel::Choice, 1> cap{{{Kernel::Closure::CAP}}};
    plan.boundaries_ = shortened;
    plan.choices_    = cap;
    RepairDetails details;
    details.inferred_rims_ = shortened;
    std::vector<Kernel::Polygon> patches;
    Check(!plan.Apply(map, 0, details, patches) && patches.empty(), "two-sided selected cap");
}
#endif

/**
 * @brief Tests nearly indistinguishable extremes and signs around the length cutoff.
 */
void SpanTolerance() {
    Points points{
        {0,       0,       0},
        {1, 1.3e-8f,  1.e-8f},
        {1,  1.e-8f, 1.3e-8f}
    };
    const auto model = Pack(
        points,
        {
            {1, 0, 2}
    });
    Report scan;
    Loop   slivers;
    Check(
        Kernel::MeasureDegeneracies(
            model,
            nullptr,
            {
    },
            scan,
            &slivers) &&
            scan.degenerate_faces_ == Loop{0} &&
            scan.degenerate_edges_ == std::vector<Edge>{{1, 2}} && slivers.empty(),
        "unsupported narrow strip at tied endpoints");

    for (auto offset : {std::nextafter(.125f, 0.f), .125f, std::nextafter(.125f, 1.f)}) {
        const auto triangle = Pack(
            {
                {0,      0, 0},
                {1,      0, 0},
                {0, offset, 0}
        },
            {{0, 1, 2}});
        Options tolerance;
        tolerance.minimum_length_ = .125;
        std::vector<Edge> edges;
        Loop              faces;
        Check(
            FindDegeneracies(triangle, edges, faces, tolerance) &&
                edges.empty() == (offset > .125f),
            "edge cutoff rounding");
        tolerance.minimum_length_ = 0;
        tolerance.minimum_area_   = .0625;
        Check(
            FindDegeneracies(triangle, edges, faces, tolerance) &&
                faces.empty() == (offset > .125f),
            "area cutoff rounding");
    }
}

/**
 * @brief Confirms that the ring index verifies length after a matching lookup prefix.
 */
void RingIdentity() {
    const Loop         indices{0, 1, 2, 3, 0, 1, 2};
    Kernel::PolygonMap map;
    map.corners_ = {0, 1, 2, 3, 4, 5, 6};
    map.offsets_ = {0, 3};
    Kernel::RingIndex table(Kernel::RingCapacity(2), UINT64_MAX);
    Check(map.IndexRing(indices, 0, table).first == 0, "triangle insertion");
    /*
     * Simulate an earlier bucket pointing at an expanded source loop.
     * The next triangle must keep a distinct owner despite a matching key.
     */
    map.offsets_ = {0, 4, 7};
    Check(map.IndexRing(indices, 1, table).first == 1, "different arity matched a stale slot");
}

/**
 * @brief Verifies the explicit stitch margin on a cap detached by a known offset.
 */
void MeasuredGap() {
    Points points;
    Faces  faces;
    Box(points, faces, {}, 1, true);
    const float gap = 1.f / 4096;
    for (unsigned i = 4; i < 8; ++i) {
        points.push_back(points[i] + glm::vec3(0, 0, gap));
    }
    faces.push_back({8, 9, 10, 11});
    auto    mesh = Pack(points, faces);
    Options limits;
    limits.stitch_distance_          = gap;
    limits.require_measured_surface_ = true;
    Report report;
    Check(
        Repair(mesh, limits, &report) && report.IsClean() && mesh.VerticesCount() == 8 &&
            report.details_.stitched_pairs_ == 4 && !report.details_.inferred_surface_ &&
            report.details_.max_local_motion_ == gap,
        "stitch at explicit distance");
    auto locked             = Pack(points, faces);
    limits.stitch_distance_ = gap * .5;
    Reject(locked, {}, limits);
#ifdef TS_HAS_SOUP_ASSIST
    Session session(locked);
    Check(session.ProtectEdge(8, 9), "detached cap edge selection");
    limits.stitch_distance_ = gap;
    Check(!session.Preview({}, limits).IsValid(), "merged locked cap edge");
#endif
}

/**
 * @brief Checks orientation handling for nonfinite volumes in the many-shell path.
 */
void InvalidVolumes() {
    Points points;
    Faces  faces;
    for (unsigned i = 0; i < 65; ++i) {
        Box(points, faces, {float(i * 2), 0, 0});
    }
    Kernel::PolygonMap map;
    Kernel::Geometry   geometry;
    Report             report;
    Check(
        map.Build(Pack(points, faces), report, {}) && geometry.Build(map, report) &&
            geometry.volumes_.size() == 65,
        "shell index");
    geometry.volumes_[64] = std::numeric_limits<double>::infinity();
    geometry.Orientation(report);
    Check(report.zero_volume_shells_ == Loop{384}, "invalid parallel volume lost its owner");
}

/**
 * @brief Distinguishes the explicit triangle-count policy from default shape preservation.
 */
void ComponentPolicy() {
    /*
     * The tetrahedron is geometrically larger but has fewer triangles.
     * Keep both by default. Only the opt-in strategy may remove the tetrahedron.
     */
    Points points{
        { 8, 0, 0},
        {12, 0, 0},
        { 8, 4, 0},
        { 8, 0, 4}
    };
    Faces faces{
        {0, 2, 1},
        {0, 1, 3},
        {1, 2, 3},
        {2, 0, 3}
    };
    Box(points, faces);
    auto original = Pack(points, faces, true, true);
    Check(Inspect(original).IsClean(), "separate components");
    for (bool largest : {false, true}) {
        auto     mesh = original;
        Pipeline policy;
        policy.strategy_               = RepairStrategy::TRIANGLES;
        policy.keep_largest_component_ = largest;
        Options limits;
        limits.expected_shells_ = largest ? 1 : 2;
        limits.expected_euler_  = largest ? 2 : 4;
        Report report;
        Check(
            policy.Run(mesh, limits, &report) && Inspect(mesh).IsClean() &&
                report.details_.discarded_components_ == size_t(largest) &&
                mesh.FacesCount() == (largest ? 12u : 16u) &&
                mesh.VerticesCount() == (largest ? 8u : 12u),
            "incorrect retained component");
        auto expected = std::span(points).subspan(largest ? 4 : 0);
        Check(
            std::ranges::is_permutation(mesh.Vertices().View(), expected) &&
                std::ranges::equal(mesh.Vertices().View(), mesh.VerticesColor().View()),
            "component choice changed measured positions");
        const Loop locked{0};
        if (largest) {
            limits.protected_faces_ = locked;
            auto protectedInput     = original;
            Check(
                Reject(protectedInput, policy, limits).preservation_failed_,
                "largest mode removed a protected component");
        }
    }
}

/**
 * @brief Ensures ambiguous adjacent warped fragments cannot replace an intact quadrilateral.
 */
void MixedDiagonals() {
    Kernel::PolygonMap map;
    map.points_ = {
        {   0,    0,  0},
        {   1,    0,  0},
        {   1,    1,  0},
        {   0,    1,  0},
        {-.1f,  .5f,  0},
        {.75f, .25f, -1},
        {.75f, .25f,  1},
        {   1, .25f,  0}
    };
    map.source_faces_ = {0, 1};
    map.polygons_.push_back({
        0, {0, 1, 2}
    });
    map.polygons_.push_back({
        0, {2, 3, 4, 0}
    });
    map.polygons_.push_back({
        1, {5, 6, 7}
    });
    Report           scan;
    Kernel::Geometry geometry;
    Check(
        geometry.Build(map, scan, Kernel::ContactQuery::PAIRS) && !geometry.pairs_.empty(),
        "transverse fragment missing");
    Check(
        !Kernel::RepairDiagonals(map, geometry, {}) &&
            map.polygons_[1].ring_ == Kernel::Ring{2, 3, 4, 0},
        "quad overwritten during triangle flip");
}

/**
 * @brief Resolves a warped cap against its own fan while keeping every wall and position.
 */
void FoldedCaps() {
    for (const auto count : {25u, 26u, 32u, 49u, 65u, 97u, 257u}) {
        for (const auto low : {0u, 2u, 4u}) {
            Points points;
            Faces  walls;
            Loop   cap(count);
            std::iota(cap.begin(), cap.end(), 0u);
            for (unsigned i = 0; i < count; ++i) {
                const auto angle = 2 * std::numbers::pi * i / count;
                points.emplace_back(std::cos(angle), std::sin(angle), i == low ? .4 : 1.);
                walls.push_back({(i + 1) % count, i, count});
            }
            points.emplace_back(0, 0, .63);

            /*
             * One low rim vertex puts the original internal diagonals through the
             * fan. Reorder the faces so either member of the pair can own the cap.
             */
            for (bool first : {false, true}) {
                auto faces = walls;
                faces.insert(first ? faces.begin() : faces.end(), cap);
                auto mesh = Pack(points, faces);
                Check(!Inspect(mesh).intersections_.empty(), "missing folded cap contact");

                Loop fixed(count);
                std::iota(fixed.begin(), fixed.end(), unsigned(first));
                Options limits;
                limits.max_local_motion_  = 0;
                limits.max_changed_faces_ = 1;
                limits.protected_faces_   = fixed;
                Report report;
                Check(
                    Repair(mesh, limits, &report) && report.IsClean() &&
                        report.details_.flipped_diagonals_ == 1 && mesh.FacesCount() == count + 2 &&
                        std::ranges::is_permutation(mesh.Vertices().View(), points) &&
                        Inspect(mesh).IsClean() && mesh.IsManifoldSurface(true),
                    "folded cap changed its measured fan");

                auto locked               = Pack(points, faces);
                limits.max_changed_faces_ = 0;
                Reject(locked, {}, limits);
            }
        }
    }
}

/**
 * @brief Rejects two nonplanar annuli after partition without leaking partial patches.
 */
void FoldedRims() {
    /*
     * The projected triangular opening lies inside the square in both cases.
     * Lifting its corners makes one partition incomplete and the other turn
     * back through the bore. Neither may alter the previously accepted cap.
     */
    for (const auto& [depth, height] : {
             std::pair{ 1.5f, .375f},
             std::pair{.125f,   .5f}
    }) {
        Kernel::PolygonMap map;
        map.points_ = {
            {    -2,     -2,  3.875f},
            {     2,     -2, -3.875f},
            {     2,      2,  3.875f},
            {    -2,      2, -3.875f},
            {-.125f, -.125f,  -depth},
            {     0, height,   depth},
            { .125f, -.125f,  -depth},
            {     3,      0,       0},
            {     4,      0,       0},
            {     3,      1,       0}
        };
        map.polygons_.push_back({
            UINT32_MAX, {0, 1, 2, 3}
        });
        map.polygons_.push_back({
            UINT32_MAX, {4, 5, 6}
        });
        const Kernel::Ring           earlier{7, 8, 9};
        const Kernel::Ring           child{1};
        std::vector<Kernel::Polygon> patches;
        patches.push_back({UINT32_MAX, earlier});
        Check(
            !Kernel::JoinSelected(map, 0, 0, child, patches) && patches.size() == 1 &&
                patches.front().ring_ == earlier,
            "failed annulus retained provisional faces");
    }
}

}

/**
 * @brief Runs the branch regression suite in both serial and threaded builds.
 * @param argc Argument count including the executable.
 * @param argv Optional --policies count or --mutate count and starting replay id.
 * @return Zero after all checks pass.
 */
int main(int argc, char** argv) {
    if (argc == 3 && std::string_view(argv[1]) == "--policies") {
        const auto count = std::stoul(argv[2]);
        Check(count && count <= 100000, "invalid policy sample count");
        PolicyMatrix(count);
        return 0;
    }
    if (argc > 1) {
        Check(
            (argc == 3 || argc == 4) && std::string_view(argv[1]) == "--mutate",
            "unknown mutation mode");
        const auto count = std::stoul(argv[2]);
        const auto first = argc == 4 ? std::stoul(argv[3]) : 0ul;
        Check(count && count <= 1000000 && first <= UINT32_MAX - count, "invalid seed range");
        MutationSweep(first, count);
        return 0;
    }
    PublicationVetoes();
    FoldedRims();
    FoldedCaps();
    ComponentPolicy();
    MixedDiagonals();
    SpanTolerance();
    RingIdentity();
    MeasuredGap();
    InvalidVolumes();
    RimChoices();
    DiagonalEligibility();
#ifdef TS_HAS_SOUP_ASSIST
    AmbiguousSelection();
#endif
    PaddedCharts();
    RejectedPatches();
    LockedSamples();
    PolicyMatrix(8);
    InvalidLayouts();
#ifdef TS_HAS_SOUP_ASSIST
    StaleBuffers();
    BoundaryChoices();
#endif
    InvalidInputs();
    MutationSweep(0, 32);
    FlatShells();
    ThinAttachments();
    Strip();
    LongEars();
    DenseCutters();
    WarpedStar();
    MultipleRims();
    ReentrantMaterial();
    UnmeasuredCorners();
    MalformedParents();
    ClearanceLimits();
#ifdef TS_HAS_SOUP_ASSIST
    StaleSelections();
#endif
    AttributeGuards();
    InvalidFragments();
    LockedContact();
    ConflictingShells();
    FoldedFan();
    OverlappingPanels();
#ifdef TS_HAS_SOUP_ASSIST
    GuidedCases();
#endif
    std::cout << "Soup Doctor path checks passed\n";
}
