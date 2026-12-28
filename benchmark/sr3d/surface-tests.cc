/**
 * @file surface-tests.cc
 * @brief Exercise one-sided sculpting and editable subdivision channels.
 */
#include "app/sr3d/model/sculpt.h"
#include "app/sr3d/model/topology.h"
#include "components/nerion/scene/geometry.h"
#include "components/nerion/scene/texture.h"
#include "components/nerion/utils/write-png.h"
#include "components/turbo-shape/soup/soup.h"
#include "components/turbo-shape/soup/doctor/report.h"
#include "app/sr3d/model/inspection.h"
#include "app/sr3d/model/inspection-sites.h"
#include "app/sr3d/model/local-repair.h"
#include "app/sr3d/model/repair-diff.h"
#include "app/sr3d/model/project-part.h"
#include "app/sr3d/model/panorama.h"
#include "app/sr3d/model/reconstruction.h"
#include <glm/gtc/matrix_transform.hpp>
#include "components/turbo-shape/voxels/distance-grid.h"
#include <chrono>
#include <cmath>
#include <fstream>
#include <limits>
#include <numbers>
#include <cstdlib>
#include <stdexcept>
#include <iostream>
using namespace XOS::Sr3d::Detail;

namespace {

/**
 * @brief Keep recovery local, non-destructive and conditional on a full second inspection.
 */
void CheckCollapsedPreview() {
    /*
     * The second triangle has a repeated position, not a repeated index. Its two
     * unique vertices can go away, but an unrelated loose vertex must stay.
     */
    auto mesh      = std::make_shared<Cage>();
    mesh->points_  = {{0, 0, 0}, {1, 0, 0}, {0, 1, 0}, {0, 0, 1}, {0, 0, 1}, {2, 2, 2}};
    mesh->corners_ = {0, 1, 2, 0, 3, 4};
    mesh->offsets_ = {0, 3, 6};
    ProjectPart part{.cage_ = mesh};
    part.world_       = glm::scale(glm::mat4(1), glm::vec3(-1, 2, 3));
    const auto source = InspectPart(part, true, true);
    if (!source.CanCleanCollapsed() || source.collapsed_ != 1 || source.candidate_) {
        throw std::runtime_error("Collapsed input must require explicit recovery");
    }
    const auto preview = PreviewCleanup(part, source);
    if (!preview.VerifiedCleanup() || preview.rechecked_->open_ != 3 ||
        preview.rechecked_->clean_ || !preview.candidate_->cage_) {
        throw std::runtime_error("A full rescan must still report the open triangle");
    }
    const auto& copy = *preview.candidate_->cage_;
    if (copy.corners_ != std::vector<std::uint32_t>{0, 1, 2} || copy.points_.size() != 4 ||
        copy.points_.back() != mesh->points_.back() || mesh->points_.size() != 6 ||
        mesh->corners_.size() != 6 || mesh->offsets_.size() != 3) {
        throw std::runtime_error("Cleanup modified winding, unrelated points or the source");
    }
    std::stop_source cancel;
    cancel.request_stop();
    part.locked_ = true;
    if (PreviewCleanup(part, source).candidate_ || InspectPart(part, false, false).CanCleanCollapsed()) {
        throw std::runtime_error("Cleanup bypassed a locked source");
    }
    part.locked_ = false;
    if (PreviewCleanup(part, source, cancel.get_token()).candidate_) {
        throw std::runtime_error("Cancelled cleanup published a candidate");
    }

    /*
     * A small but nonzero local edge can round to zero after a large translation.
     * A stale diagnosis must never permit deleting that triangle.
     */
    mesh->points_[4].x = 1.e-6f;
    part.world_[3].x   = 100.f;
    if (InspectPart(part, false, false).CanCleanCollapsed() ||
        PreviewCleanup(part, source).candidate_) {
        throw std::runtime_error("World-space rounding authorized removal of a thin face");
    }
    mesh->points_[4] = {0, 0, 2};
    if (InspectPart(part, false, false).CanCleanCollapsed() ||
        PreviewCleanup(part, source).candidate_) {
        throw std::runtime_error("An ambiguous collinear face was silently removed");
    }

    /*
     * Two healthy triangles touch across a collapsed seam. A simple deletion would
     * leave both sides of their common edge exposed. The last point is coincident
     * too, but outside the seam and must not be globally welded.
     */
    mesh->points_  = {{0, 0, 0}, {1, 0, 0}, {1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {1, 0, 0}};
    mesh->corners_ = {0, 1, 3, 2, 0, 4, 1, 0, 2};
    mesh->offsets_ = {0, 3, 6, 9};
    part.world_    = glm::mat4(1);
    const auto seam   = InspectPart(part, false, false);
    const auto joined = PreviewCleanup(part, seam);
    if (!joined.VerifiedCleanup() || joined.rechecked_->open_ != 4 ||
        joined.candidate_->cage_->points_.size() != 5 ||
        joined.candidate_->cage_->corners_ != std::vector<std::uint32_t>{0, 1, 2, 1, 0, 3}) {
        throw std::runtime_error("Collapsed seam introduced a crack or welded a separate vertex");
    }
}

/**
 * @brief Preserve unrequested openings, authored vertices and existing face numbering.
 */
void CheckLocalPatches() {
    auto mesh = std::make_shared<Cage>();
    for (const int scale : {1, 2}) {
        const auto base = std::uint32_t(mesh->points_.size());
        const auto x    = scale == 1 ? -10.f : 5.f;
        for (float z : {0.f, 5.f}) {
            mesh->points_.insert(
                mesh->points_.end(),
                {
                    {            x,           0, z},
                    {x + 3 * scale,           0, z},
                    {x + 3 * scale, 4.f * scale, z},
                    {            x, 4.f * scale, z}
            });
        }
        for (const auto id : {3, 2, 1, 0, 0, 1, 5, 4, 1, 2, 6, 5, 2, 3, 7, 6, 3, 0, 4, 7}) {
            mesh->corners_.push_back(base + id);
            if (mesh->corners_.size() % 4 == 0) {
                mesh->offsets_.push_back(mesh->corners_.size());
            }
        }
    }
    ProjectPart part{.cage_ = mesh};
    part.world_       = glm::scale(glm::mat4(1), glm::vec3(-10, 10, 6));
    const auto report = InspectPart(part, false, false);
    if (!report.CanPatch() || report.openings_ != 2 || report.open_ != 8 ||
        report.Sites(1)[0].diameter_ != 100. || report.Sites(1)[1].diameter_ != 50.) {
        throw std::runtime_error("Mirrored boundary sizes or ordering lost");
    }

    using Scope               = RepairPlan::Scope;
    auto positive             = part;
    positive.world_[0].x      = 10;
    const auto positiveSource = InspectPart(positive, false, false);
    const auto both           = PatchOpenings(positive, positiveSource, {Scope::SMALL, 10000}, 0);
    if (!both.candidate_ || !both.rechecked_ || !both.rechecked_->clean_ ||
        PatchOpenings(positive, both, {Scope::CURRENT}, 1).candidate_) {
        throw std::runtime_error("Positive winding failed or a stale candidate escaped");
    }
    const auto smaller = PatchOpenings(part, report, {Scope::SMALL, 5000}, 0);
    const auto larger  = PatchOpenings(part, report, {Scope::CURRENT}, 0);
    for (const auto* draft : {&smaller, &larger}) {
        if (!draft->candidate_ || !draft->rechecked_ || !draft->rechecked_->CanPatch() ||
            draft->rechecked_->clean_ || draft->rechecked_->open_ != 4 ||
            draft->rechecked_->openings_ != 1 || !draft->inferred_faces_ ||
            *draft->inferred_faces_ != std::vector<std::uint32_t>{10, 11} || !draft->difference_ ||
            !draft->difference_->rim_ || !draft->difference_->surface_ ||
            draft->difference_->source_ || draft->difference_->surface_->Indices().size() != 6) {
            throw std::runtime_error(
                "A scoped fill must close one hole and leave the other locatable");
        }
        const auto& output = *draft->candidate_->cage_;
        if (mesh->corners_.size() != 40 || output.points_ != mesh->points_ ||
            !std::equal(mesh->corners_.begin(), mesh->corners_.end(), output.corners_.begin()) ||
            !std::equal(mesh->offsets_.begin(), mesh->offsets_.end(), output.offsets_.begin()) ||
            draft->rechecked_->Sites(1)[0].diameter_ != (draft == &smaller ? 100. : 50.)) {
            throw std::runtime_error("Scoped repair damaged unselected geometry");
        }
    }
    auto next         = part;
    next.cage_        = smaller.candidate_->cage_;
    const auto closed = PatchOpenings(next, *smaller.rechecked_, {Scope::CURRENT}, 0);
    if (!closed.candidate_ || !closed.rechecked_ || !closed.rechecked_->clean_) {
        throw std::runtime_error("A second scoped fill did not verify the whole mesh");
    }

    std::stop_source cancel;
    cancel.request_stop();
    auto moved = part;
    moved.world_[3].x += 2;
    auto incomplete      = report;
    incomplete.complete_ = false;
    auto locked          = part;
    locked.locked_       = true;
    if (PatchOpenings(part, report, {Scope::SMALL, 4999}, 1).candidate_ ||
        PatchOpenings(part, report, {Scope::CURRENT}, 2).candidate_ ||
        PatchOpenings(part, report, {Scope::CURRENT}, 1, cancel.get_token()).candidate_ ||
        PatchOpenings(moved, report, {Scope::CURRENT}, 0).candidate_ ||
        PatchOpenings(locked, report, {Scope::CURRENT}, 0).candidate_ ||
        PatchOpenings(part, incomplete, {Scope::CURRENT}, 0).candidate_) {
        throw std::runtime_error("Unsafe or empty request silently fell back to full repair");
    }
}

/**
 * @brief Check boundary classification independently of the doctor's own edge sorting.
 * @throws std::runtime_error When an uncertain cycle is counted or a source point is lost.
 */
void CheckOpeningGuides() {
    /*
     * Two disjoint rings use interleaved vertices and inconsistent edge winding.
     * The larger cycle should be first and its four sides must stay connected.
     */
    Cage world;
    world.points_ = {
        {0, 0, 0},
        {6, 0, 0},
        {4, 0, 0},
        {7, 0, 0},
        {4, 4, 0},
        {7, 1, 0},
        {0, 4, 0},
        {6, 1, 0}
    };
    XOS::TS::SoupDoctor::Report report;
    report.valid_      = true;
    report.complete_   = true;
    report.open_edges_ = {
        {1, 3},
        {0, 2},
        {3, 5},
        {4, 2},
        {7, 5},
        {4, 6},
        {1, 7},
        {6, 0}
    };
    std::size_t count = 0;
    auto        sites = LocateSites(world, report, count, {});
    if (!sites || count != 2 || (*sites)[1].size() != 2 || (*sites)[1][0].Bounds()[1][0] != 4 ||
        (*sites)[1][1].Bounds()[0][0] != 6) {
        throw std::runtime_error("Independent openings were not separated in world space");
    }
    for (const auto& loop : (*sites)[1]) {
        const auto points = loop.Points();
        for (std::size_t i = 0; i < points.size(); ++i) {
            const auto& a = points[i];
            const auto& b = points[(i + 1) % points.size()];
            if ((a[0] == b[0]) == (a[1] == b[1])) {
                throw std::runtime_error("Opening contour connected nonadjacent corners");
            }
        }
    }

    /*
     * A branch, two parallel copies of one edge, a broken chain or a partial
     * inspection invalidates the cycle count for the whole category.
     */
    const auto expectEdges = [&] {
        count              = 99;
        const auto markers = LocateSites(world, report, count, {});
        if (!markers || count || (*markers)[1].empty() ||
            !std::ranges::all_of(
                (*markers)[1], [](const auto& site) { return site.Points().size() == 2; })) {
            throw std::runtime_error("Unverified opening reported as closed loop");
        }
    };
    report.complete_ = false;
    expectEdges();
    report.complete_ = true;
    report.open_edges_.push_back({0, 1});
    expectEdges();
    report.open_edges_ = {
        {0, 2},
        {2, 4},
        {4, 6},
        {6, 0},
        {1, 3},
        {3, 1}
    };
    expectEdges();
    report.open_edges_.pop_back();
    expectEdges();

    /*
     * A loop larger than the inline array must retain even its furthest points.
     * An over-budget cycle may only provide a bounded sample of individual edges.
     */
    const auto circle = [&](std::uint32_t size) {
        world.points_.clear();
        report.open_edges_.clear();
        for (std::uint32_t i = 0; i < size; ++i) {
            const double angle = 2 * std::numbers::pi * i / size;
            world.points_.emplace_back(std::cos(angle), std::sin(angle), 0);
            report.open_edges_.push_back({i, (i + 1) % size});
        }
    };
    circle(16);
    sites = LocateSites(world, report, count, {});
    if (!sites || count != 1 || (*sites)[1].size() != 1 || (*sites)[1][0].Points().size() != 16 ||
        (*sites)[1][0].Bounds()[0][1] != -1) {
        throw std::runtime_error("Long boundary lost its extent");
    }
    circle(8193);
    expectEdges();
    std::stop_source cancel;
    cancel.request_stop();
    if (LocateSites(world, report, count, cancel.get_token()) || count) {
        throw std::runtime_error("Cancelled inspection published stale openings");
    }
}

/** @brief Check exterior connectivity independently of mesh extraction and winding. */
void CheckExteriorFill() {
    using namespace XOS::TS::Detail;
    DistanceGrid           grid(1, 2);
    std::vector<Triangle3> triangles;
    const auto             box = [&](glm::dvec3 center, glm::dvec3 half, bool reverse = false) {
        for (int axis = 0; axis < 3; ++axis) {
            for (int sign : {-1, 1}) {
                glm::dvec3 n(0), u(0), v(0);
                n[axis]           = sign;
                u[(axis + 1) % 3] = 1;
                v[(axis + 2) % 3] = sign * (reverse ? -1 : 1);
                const auto p      = center + n * half;
                const auto a = p - u * half - v * half, b = p + u * half - v * half,
                           c = p + u * half + v * half, d = p - u * half + v * half;
                triangles.push_back({a, b, c});
                triangles.push_back({a, c, d});
            }
        }
    };
    box({}, glm::dvec3(9.25));
    box({}, glm::dvec3(4.25), true);
    grid.Rasterize(triangles);
    if (grid.At({0, 0, 0}) <= 0 || grid.At({6, 0, 0}) >= 0) {
        throw std::runtime_error("Hollow control");
    }
    grid.Clear();
    grid.Rasterize(triangles, true);
    if (grid.At({0, 0, 0}) >= 0 || grid.At({6, 0, 0}) >= 0 || grid.At({10, 0, 0}) <= 0) {
        throw std::runtime_error("Enclosed cavity fill");
    }
    triangles.clear();
    grid.Clear();
    box({0, 0, 0}, {6.25, 6.25, .75});
    box({1000000, 0, 0}, glm::dvec3(3.25));
    for (size_t i = 0; i < triangles.size(); i += 2) {
        std::swap(triangles[i][0], triangles[i][1]);
    }
    grid.Rasterize(triangles, true);
    if (grid.At({0, 0, 0}) >= 0 || grid.At({0, 0, 1}) <= 0 || grid.At({1000000, 0, 0}) >= 0 ||
        grid.At({500000, 0, 0}) <= 0) {
        throw std::runtime_error("Thin or separate shells");
    }
    // Four walls form a square bore. Both openings must remain connected to infinity.
    for (int axis = 0; axis < 3; ++axis) {
        triangles.clear();
        grid.Clear();
        const int u = (axis + 1) % 3, v = (axis + 2) % 3;
        for (int sign : {-1, 1}) {
            glm::dvec3 center(0), half(6.25);
            half[u]   = 2;
            center[u] = sign * 4.25;
            box(center, half);
            center[u] = 0;
            center[v] = sign * 4.25;
            half[v]   = 2;
            half[u]   = 2.25;
            box(center, half);
        }
        grid.Rasterize(triangles, true);
        Lattice p(0);
        p[u] = 4;
        if (grid.At({0, 0, 0}) <= 0 || grid.At(p) >= 0) {
            throw std::runtime_error("Through hole sealed");
        }
    }
    for (int side = 0; side < 6; ++side) {
        triangles.clear();
        grid.Clear();
        box({}, glm::dvec3(5.25));
        triangles.erase(triangles.begin() + 2 * side, triangles.begin() + 2 * side + 2);
        grid.Rasterize(triangles, true);
        if (!grid.Empty()) {
            throw std::runtime_error("Open shell accepted as solid");
        }
    }
    std::cout << "Exterior fill passed: nested, thin, distant, mixed winding, three bores, six "
                 "openings\n";
}

/** @brief Stamp once at the center from the positive Z side. */
SculptResult Stamp(
    const std::shared_ptr<const Cage>& mesh,
    SculptResult                       version,
    SculptSettings                     options,
    double                             radius) {
    return Sculpt(
        mesh,
        version,
        options,
        [n = 0, radius]() mutable -> std::optional<SculptRay> {
            if (n++) {
                return {};
            }
            return SculptRay{
                {     0, 0, 300},
                {     0, 0,  -1},
                {radius, 0,   0}
            };
        },
        {},
        {});
}

/** @brief Opposing faces and a disconnected plate must remain stationary. */
void Plate(bool stack, bool fold = false) {
    auto               mesh = std::make_shared<Cage>();
    constexpr unsigned side = 33, area = side * side;
    for (int z : {1, -1}) {
        for (int y = -16; y <= 16; ++y) {
            for (int x = -16; x <= 16; ++x) {
                mesh->points_.emplace_back(x, y, z * .5);
            }
        }
    }
    auto face = [&](unsigned a, unsigned b, unsigned c, unsigned d) {
        mesh->corners_.insert(mesh->corners_.end(), {a, b, c, d});
        mesh->offsets_.push_back(mesh->corners_.size());
    };
    for (unsigned y = 0; y < side - 1; ++y) {
        for (unsigned x = 0; x < side - 1; ++x) {
            auto a = x + y * side, b = a + area;
            face(a, a + 1, a + 1 + side, a + side);
            face(b, b + side, b + 1 + side, b + 1);
        }
    }
    auto wall = [&](unsigned a, unsigned b) { face(b, a, a + area, b + area); };
    for (unsigned i = 0; i < side - 1; ++i) {
        wall(i, i + 1);
        wall((i + 1) * side - 1, (i + 2) * side - 1);
        wall(area - side + i + 1, area - side + i);
        wall((i + 1) * side, i * side);
    }
    if (fold) {
        // Join the two sheets along their far edge to make a U-shaped shell.
        mesh->corners_.resize(8 * (side - 1) * (side - 1));
        mesh->offsets_.resize(mesh->corners_.size() / 4 + 1);
        for (unsigned i = 0; i < side - 1; ++i) {
            wall(i, i + 1);
        }
    }
    if (stack) {
        auto points = mesh->points_;
        for (auto point : points) {
            point.z -= 2.0;
            mesh->points_.push_back(point);
        }
        auto ids = mesh->corners_;
        for (auto id : ids) {
            mesh->corners_.push_back(id + 2 * area);
        }
        for (unsigned i = 4; i <= ids.size(); i += 4) {
            mesh->offsets_.push_back(ids.size() + i);
        }
    }

    auto result = Stamp(mesh, {}, {}, 8);
    if (!result || result->cage_->points_.size() != mesh->points_.size()) {
        throw std::runtime_error("Invalid plate stroke");
    }
    int front = 0;
    for (size_t i = 0; i < mesh->points_.size(); ++i) {
        if (mesh->points_[i] == result->cage_->points_[i]) {
            continue;
        }
        if (i >= area) {
            throw std::runtime_error("Surface leakage");
        }
        ++front;
    }
    if (front != 193) {
        throw std::runtime_error("Brush footprint changed");
    }
}

/** @brief A fully protected pole survives both applied and live subdivision. */
void Mask() {
    auto test = MakePrimitive(DefaultPrimitive(2, 160));
    auto cage = std::make_shared<Cage>();
    for (auto& v : test.geometry_->Vertices()) {
        auto p = v.position_;
        cage->points_.emplace_back(p.x_, p.y_, p.z_);
    }
    ReadPolygons(*cage, *test.source_);
    auto mask = Stamp(cage, {}, {.brush_ = 37, .strength_ = 100}, 25);
    if (!mask || !mask->cage_->channels_) {
        throw std::runtime_error("No mask");
    }
    for (auto action : {MeshAction::PREVIEW, MeshAction::APPLY}) {
        auto v = EvaluateMesh(mask->cage_, {.action_ = action, .level_ = 1});
        if (!v || !v->sculpt_) {
            throw std::runtime_error("Subdivision dropped mask");
        }
        auto after = Stamp(v->cage_, v, {.strength_ = 5}, 25);
        if (!after || !after->sculpt_ || after->level_ != v->level_ ||
            after->display_->Indices().size() != v->display_->Indices().size()) {
            throw std::runtime_error("Stroke discarded detail");
        }
    }
}
}

void CheckSculptChannels();

/** @brief Run protected surface and attribute checks. */
void CheckSculptSurfaces() {
    CheckSculptChannels();
    CheckOpeningGuides();
    CheckLocalPatches();
    CheckCollapsedPreview();
    CheckExteriorFill();
    auto test = MakePrimitive(DefaultPrimitive(0, 20));
    auto cage = std::make_shared<Cage>();
    for (const auto& v : test.geometry_->Vertices()) {
        auto p = v.position_;
        cage->points_.emplace_back(p.x_, p.y_, p.z_);
    }
    ReadPolygons(*cage, *test.source_);
    ProjectPart part{.cage_ = cage, .selected_ = true};
    part.world_ =
        glm::scale(glm::translate(glm::mat4(1), glm::vec3(30, 0, 0)), glm::vec3(-1.5f, 1, 1));
    auto good = InspectPart(part, false, false);
    if (!good.clean_ || good.partial_ || good.sites_ || good.open_ || good.openings_ ||
        good.inferred_faces_) {
        throw std::runtime_error("Closed cube failed inspection");
    }
    for (float pitch : {.01f, 2.f, 64.f}) {
        auto rebuilt = Reconstruct(part, pitch, false);
        if (!rebuilt.candidate_ ||
            !InspectPart({.cage_ = rebuilt.candidate_->cage_}, false, false).clean_) {
            throw std::runtime_error("Scaled voxel cube");
        }
    }
    auto solid = Reconstruct(part, 1, true, {}, true);
    if (!solid.solid_ || !solid.candidate_ ||
        !InspectPart({.cage_ = solid.candidate_->cage_}, false, false).clean_) {
        throw std::runtime_error("Solid reconstruction failed output checks");
    }
    auto hidden     = part;
    hidden.hidden_  = true;
    hidden.world_   = glm::translate(glm::mat4(1), glm::vec3(-1000, 0, -1000));
    auto upper      = part;
    upper.selected_ = false;
    upper.world_    = glm::translate(glm::mat4(1), glm::vec3(95, 50, 30));
    const Project assembly{part, upper, hidden};
    auto          tmp = std::filesystem::temp_directory_path() /
               ("sr3d-probe-" +
                std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    if (!std::filesystem::create_directory(tmp)) {
        throw std::runtime_error("Test path");
    }
    for (auto ext : {"cube.stl", "cube.3mf", "cube.obj"}) {
        auto       file   = tmp / ext;
        const auto verify = [&](glm::vec3 expectedLow, glm::vec3 expectedHigh) {
            // The loader recenters display buffers. Inspect the actual coordinates on disk.
            const auto read = LoadModel(file);
            if (!read.geometry_ || !read.source_) {
                throw std::runtime_error(ext);
            }
            const auto points = read.source_->Vertices().View();
            auto       low    = points.front();
            auto       high   = low;
            for (auto point : points) {
                low  = glm::min(low, point);
                high = glm::max(high, point);
            }
            if (glm::length(low - expectedLow) > .01f || glm::length(high - expectedHigh) > .01f) {
                throw std::runtime_error(std::string("Wrong placement in ") + ext);
            }
        };
        if (!ExportMesh(assembly, true, file)) {
            throw std::runtime_error("World export failed");
        }
        verify({15, -10, -10}, {45, 10, 10});
        if (!ExportMesh(assembly, true, file, ExportPosition::BED_CENTER)) {
            throw std::runtime_error("Selection centering failed");
        }
        verify({-15, -10, 0}, {15, 10, 20});
        if (!ExportMesh(assembly, false, file, ExportPosition::BED_CENTER) ||
            assembly[0].world_ != part.world_ || assembly[1].world_ != upper.world_) {
            throw std::runtime_error("Export mutated an assembly transform");
        }
        verify({-45, -35, 0}, {45, 35, 50});
        if (ExportMesh({hidden}, false, file, ExportPosition::BED_CENTER)) {
            throw std::runtime_error("Empty output replaced an existing file");
        }
        verify({-45, -35, 0}, {45, 35, 50});
        std::filesystem::remove(file);
    }
    auto path     = tmp / "roundtrip.sr3d";
    auto sphere   = MakePrimitive(DefaultPrimitive(2, 160));
    auto editable = std::make_shared<Cage>();
    for (auto& v : sphere.geometry_->Vertices()) {
        auto p = v.position_;
        editable->points_.emplace_back(p.x_, p.y_, p.z_);
    }
    ReadPolygons(*editable, *sphere.source_);
    auto        masked = Stamp(editable, {}, {.brush_ = 37, .strength_ = 100}, 25);
    auto        live   = EvaluateMesh(masked->cage_, {.level_ = 1});
    ProjectPart sculpt{.cage_ = live->cage_, .version_ = live, .name_ = "Sculpt"};
    auto        remeshed = Reconstruct(sculpt, 7, false);
    if (!remeshed.candidate_ || !remeshed.candidate_->cage_->channels_) {
        throw std::runtime_error("Voxel mask reprojection");
    }
    auto parametric       = part;
    parametric.kind_      = 0;
    parametric.generator_ = DefaultPrimitive(0, 20);
    if (!SaveProject({sculpt, parametric}, path) || SaveProject({ProjectPart{}}, path)) {
        throw std::runtime_error("Unprotected project write");
    }
    auto restored = LoadProject(path).value();
    if (restored.size() != 2 || !restored[0].cage_->channels_ ||
        restored[0].version_->level_ != 1 || restored[1].generator_ != parametric.generator_ ||
        restored[1].world_ != part.world_) {
        throw std::runtime_error("Project data lost");
    }
    std::filesystem::resize_file(path, 62);
    if (LoadProject(path)) {
        throw std::runtime_error("Partial project accepted");
    }
    if (!SaveProject({}, path) || !LoadProject(path).value().empty()) {
        throw std::runtime_error("Empty scene lost");
    }
    /*
     * Legacy projects resume adaptive framing. New documents retain the dormant lens
     * even when saved in orthographic mode. Invalid data must leave all outputs intact.
     */
    const ProjectCamera authored{
        {23.5f, 85.25f},
        false
    };
    ProjectCamera optics = authored;
    if (!LoadProject(path, nullptr, nullptr, nullptr, &optics) || optics != ProjectCamera{}) {
        throw std::runtime_error("Legacy project did not restore the original camera");
    }
    const Project cameraScene{parametric};
    if (!SaveProject(cameraScene, path, {}, nullptr, {}, authored) ||
        !LoadProject(path, nullptr, nullptr, nullptr, &optics) || optics != authored ||
        SaveProject({}, path, {}, nullptr, {}, {{0, 50}, true})) {
        throw std::runtime_error("Physical camera project round trip failed");
    }
    {
        /*
         * The sensor width follows the magic, version and one-byte projection.
         */
        std::fstream file(path, std::ios::binary | std::ios::in | std::ios::out);
        const float  invalid = std::numeric_limits<float>::quiet_NaN();
        file.seekp(9);
        file.write(reinterpret_cast<const char*>(&invalid), sizeof(invalid));
    }
    if (LoadProject(path, nullptr, nullptr, nullptr, &optics) || optics != authored) {
        throw std::runtime_error("Malformed project camera changed output optics");
    }
    if (!SaveProject({}, path)) {
        throw std::runtime_error("Could not restore the empty scene fixture");
    }
    std::filesystem::resize_file(path, 11);
    if (LoadProject(path)) {
        throw std::runtime_error("Truncated header treated as empty scene");
    }
    Lighting rig;
    rig.enabled_     = true;
    rig.environment_ = 1;
    rig.ibl_color_   = 0xc4dfff;
    rig.lamps_       = {{Lamp::POINT}, {Lamp::SPOT}, {Lamp::DIRECTIONAL}, {Lamp::AREA}};
    rig.lamps_.back().width_  = 265;
    rig.lamps_.back().height_ = 112;
    rig.lamps_.back().color_  = 0xffbf80;
    Lighting opened;
    if (!SaveProject({parametric}, path, rig) || !LoadProject(path, &opened) || opened != rig) {
        throw std::runtime_error("Project lighting lost");
    }
    std::filesystem::resize_file(path, std::filesystem::file_size(path) - 1);
    opened = {};
    if (LoadProject(path, &opened) || opened != Lighting{}) {
        throw std::runtime_error("Incomplete project changed scene lighting");
    }
    SceneOutline restoredTree;
    auto         tree                    = SceneOutline::Flat(1, 4);
    const auto   folder                  = tree.Insert(SceneKind::FOLDER, -1, 0, "装配");
    const auto   meshId                  = tree.Id(SceneKind::OBJECT, 0);
    tree.rows_[tree.Find(meshId)].alias_ = "Body";
    if (!tree.Move({meshId, tree.Id(SceneKind::LIGHT, 2)}, folder, SceneDrop::INSIDE)) {
        throw std::runtime_error("Mixed scene fixture");
    }
    tree.rows_.front().expanded_ = false;
    if (!SaveProject({parametric}, path, rig, &tree) ||
        !LoadProject(path, &opened, &restoredTree) || opened != rig || !restoredTree.Valid(1, 4) ||
        restoredTree.rows_.size() != tree.rows_.size()) {
        throw std::runtime_error("Missing hierarchy");
    }
    for (std::size_t i = 0; i < tree.rows_.size(); ++i) {
        auto row = restoredTree.rows_[i];
        row.id_  = tree.rows_[i].id_;
        if (row != tree.rows_[i]) {
            throw std::runtime_error("Group order, disclosure or alias changed");
        }
    }
    const auto hdr = tmp / "sample.hdr";
    {
        std::ofstream stream(hdr, std::ios::binary);
        stream << "#?RADIANCE\nFORMAT=32-bit_rle_rgbe\n\n-Y 2 +X 4\n";
        for (int i = 0; i < 8; ++i) {
            stream.write("\x80\x40\x20\x81", 4);
        }
    }
    const auto image = Panorama::Load(hdr);
    if (!image || !image->map_ || image->rgb_.size() != 24 || image->rgb_[0] != 0x3c00 ||
        image->preview_.size() != Panorama::preview_width_ * Panorama::preview_height_ * 4) {
        throw std::runtime_error("HDR preview or radiance lost");
    }
    std::filesystem::remove(hdr);

    /*
     * A full-width thumbnail must display the file dimensions even after downsampling
     * and after the original asset is deleted. A mid-gray sRGB patch must stay gray.
     */
    const auto png = tmp / "local.PNG";
    XOS::Nerion::Image raster{{1400, 700}, std::vector<std::uint8_t>(1400 * 700 * 4, 128)};
    for (std::size_t i = 3; i < raster.pixels_.size(); i += 4) {
        raster.pixels_[i] = 255;
    }
    XOS::Nerion::Detail::WritePng(raster, png, true);
    auto mapped = rig;
    mapped.panorama_ = Panorama::Load(png);
    mapped.ibl_energy_ = 79;
    auto guide = LoadReference(png);
    std::filesystem::remove(png);
    if (!SaveProject({parametric}, path, mapped) || !LoadProject(path, &opened) ||
        !opened.panorama_ || !opened.panorama_->map_ || opened.panorama_->hdr_ ||
        opened.panorama_->source_width_ != 1400 || opened.panorama_->source_height_ != 700 ||
        opened.panorama_->width_ != 1024 || opened.panorama_->height_ != 512 ||
        opened.panorama_->name_ != "local.PNG" || opened.panorama_->preview_[0] != 128 ||
        opened.panorama_->rgb_ != mapped.panorama_->rgb_) {
        throw std::runtime_error("PNG source dimensions, colors or embedded radiance lost");
    }
    if (!guide.geometry_ || !guide.reference_ || guide.name_ != "local.PNG" ||
        guide.extents_ != std::array<float, 3>{100.f, 50.f, 0.f} || guide.vertices_ ||
        guide.triangles_ || LoadReference(png).geometry_) {
        throw std::runtime_error("Reference plane scale, statistics or failed import");
    }
    ProjectPart reference{.name_ = guide.name_, .selected_ = true, .reference_ = guide.reference_};
    reference.pose_.position_ = {3, 4, 5};
    if (!SaveProject({parametric, reference}, path, mapped)) {
        throw std::runtime_error("Cannot embed scene reference");
    }
    auto mixed = LoadProject(path, &opened);
    if (!mixed || mixed->size() != 2 || !mixed->back().reference_ || mixed->back().version_ ||
        mixed->back().pose_.position_ != reference.pose_.position_ ||
        mixed->back().reference_->GetImage().pixels_ != raster.pixels_ ||
        MakeReference(mixed->back().reference_).extents_ != guide.extents_ || !opened.panorama_ ||
        opened.panorama_->rgb_ != mapped.panorama_->rgb_ ||
        opened.ibl_energy_ != mapped.ibl_energy_) {
        throw std::runtime_error("Reference image must survive removal of the original file");
    }
    const auto mesh = tmp / "reference-free.stl";
    if (!ExportMesh(*mixed, false, mesh) || LoadModel(mesh).triangles_ != test.triangles_ ||
        ExportMesh({reference}, false, mesh)) {
        throw std::runtime_error("Reference image entered the print pipeline");
    }
    std::filesystem::remove(mesh);
    if (!SaveProject({reference}, path) || !LoadProject(path).value().front().reference_) {
        throw std::runtime_error("Reference-only project without environment");
    }
    const auto legacy = LoadProject(path);
    if (!legacy || legacy->front().reference_opacity_ != 100) {
        throw std::runtime_error("An existing image must remain fully visible");
    }
    reference.reference_opacity_ = 37;
    SceneOutline hierarchy;
    if (!SaveProject({parametric, reference}, path, mapped)) {
        throw std::runtime_error("Guide opacity write failed");
    }
    const auto translucent = LoadProject(path, &opened, &hierarchy);
    if (!translucent || translucent->size() != 2 || !translucent->back().reference_ ||
        translucent->back().reference_opacity_ != 37 ||
        translucent->back().reference_->GetImage().pixels_ != raster.pixels_ ||
        !hierarchy.Valid(2, int(opened.lamps_.size()))) {
        throw std::runtime_error("Guide opacity did not survive independently of source pixels");
    }
    reference.reference_opacity_ = 101;
    if (SaveProject({reference}, path) || !LoadProject(path)) {
        throw std::runtime_error("Invalid guide opacity replaced the document");
    }
    std::filesystem::resize_file(path, 72);
    if (LoadProject(path)) {
        throw std::runtime_error("Incomplete reference accepted");
    }
    auto source     = std::make_shared<Panorama>();
    source->name_   = "studio.hdr";
    source->width_  = 2;
    source->height_ = 1;
    source->rgb_ = {0x3c00, 0x3800, 0, 0, 0x3c00, 0x3800};
    source->Bake();
    auto moved = rig;
    moved.lamps_[1].azimuth_ = 24.3875f;
    moved.lamps_[1].elevation_ = -6.75f;
    moved.lamps_[1].distance_ = 381.5625f;
    moved.lamps_[1].reference_ = 380;
    if (!SaveProject({parametric}, path, moved) || !LoadProject(path, &opened) ||
        opened.lamps_ != moved.lamps_) {
        throw std::runtime_error("Fractional Transformer pose lost on project reload");
    }
    auto extended = rig;
    extended.rotation_ = 113;
    extended.ambient_on_ = false;
    extended.lamps_[0].reference_ = 162;
    extended.panorama_ = source;
    if (!SaveProject({parametric}, path, extended) || !LoadProject(path, &opened) ||
        !opened.panorama_ || !opened.panorama_->map_ || opened.panorama_->rgb_ != source->rgb_ ||
        opened.panorama_->name_ != source->name_ || opened.rotation_ != 113 ||
        opened.ambient_on_ || opened.lamps_.front().Reference() != 162) {
        throw std::runtime_error("Embedded illumination did not survive project reload");
    }
    std::filesystem::resize_file(path, std::filesystem::file_size(path) - 1);
    if (LoadProject(path, &opened) || !opened.panorama_) {
        throw std::runtime_error("Truncated panorama replaced the open document");
    }
    /*
     * Version 4 stored only the filtered dimensions. Confirm the older embedded
     * payload still opens without attempting to read version 5 source metadata.
     */
    if (!SaveProject({parametric}, path, extended)) {
        throw std::runtime_error("Could not create legacy panorama fixture");
    }
    std::filesystem::resize_file(path, std::filesystem::file_size(path) - 5);
    {
        std::fstream legacy(path, std::ios::binary | std::ios::in | std::ios::out);
        legacy.seekp(4);
        legacy.put(4);
    }
    if (!LoadProject(path, &opened) || !opened.panorama_ || !opened.panorama_->hdr_ ||
        opened.panorama_->source_width_ != 2 || opened.panorama_->source_height_ != 1 ||
        opened.panorama_->rgb_ != source->rgb_) {
        throw std::runtime_error("Legacy environment could not be restored");
    }
    auto painted = parametric;
    auto clay = Recipe(FinishKind::CLAY, 2);
    auto pixels = std::make_shared<FinishImage>();
    pixels->width_ = pixels->height_ = 1;
    pixels->rgba_ = {1, 2, 3, 255};
    clay.maps_[int(Channel::COLOR)] = {4, pixels};
    clay.maps_[int(Channel::ROUGH)] = {4, pixels};
    painted.finishes_.Store(Recipe(FinishKind::GLASS, 1));
    painted.finishes_.Store(clay);
    if (!SaveProject({painted, parametric}, path, rig)) {
        throw std::runtime_error("Saving materials failed");
    }
    auto paintedProject = LoadProject(path, &opened);
    if (!paintedProject || paintedProject->size() != 2 || opened != rig ||
        paintedProject->back().finishes_ != FinishBook{}) {
        throw std::runtime_error("Material project could not be read");
    }
    auto& palette = paintedProject->front().finishes_;
    const auto& material = palette.Current();
    const auto& bitmap = material.maps_[int(Channel::COLOR)].image_;
    if (material.kind_ != FinishKind::CLAY || material.values_ != clay.values_ ||
        !bitmap || bitmap->rgba_ != pixels->rgba_ ||
        bitmap != material.maps_[int(Channel::ROUGH)].image_) {
        throw std::runtime_error("Per-object paint or shared maps lost");
    }
    palette.Select(FinishKind::GLASS);
    if (palette.Current() != Recipe(FinishKind::GLASS, 1)) {
        throw std::runtime_error("Inactive surface lost");
    }
    if (material.Get(Channel::EMISSION) != 0xffffff || material.Get(Channel::EMISSION_POWER)) {
        throw std::runtime_error("Legacy materials became emissive");
    }
    clay.Set(Channel::EMISSION, 0xf37522);
    clay.Set(Channel::EMISSION_POWER, 475);
    clay.maps_[int(Channel::EMISSION)] = {4, pixels};
    painted.finishes_.Store(clay);
    painted.finishes_.Select(FinishKind::GLASS);
    if (!SaveProject({painted, parametric}, path, rig)) {
        throw std::runtime_error("Cannot save emission");
    }
    auto luminous = LoadProject(path, &opened);
    if (!luminous || luminous->size() != 2 || opened != rig) {
        throw std::runtime_error("Cannot open emission");
    }
    auto& stored = luminous->front().finishes_;
    stored.Select(FinishKind::CLAY);
    const auto& reloadedGlow = stored.Current();
    if (reloadedGlow.values_ != clay.values_ ||
        reloadedGlow.maps_[int(Channel::EMISSION)].image_ != reloadedGlow.maps_[int(Channel::COLOR)].image_ ||
        !reloadedGlow.maps_[int(Channel::EMISSION)].image_) {
        throw std::runtime_error("Inactive emissive material lost tint, intensity or texture");
    }
    std::filesystem::resize_file(path, std::filesystem::file_size(path) - 1);
    if (LoadProject(path)) {
        throw std::runtime_error("Truncated material block accepted");
    }
    std::filesystem::remove(path);
    std::filesystem::remove(tmp);
    cage->offsets_.pop_back();
    cage->corners_.resize(cage->offsets_.back());
    const auto open = InspectPart(part, false, false);
    if (open.partial_ || !open.complete_ || open.open_ != 4 || open.clean_ || open.openings_ != 1 ||
        open.Sites(1).size() != 1 || !open.Sites(-1).empty() || !open.Sites(3).empty()) {
        throw std::runtime_error("Open edges missed");
    }
    /*
     * The selection must be on the transformed object, including its mirrored basis.
     */
    for (const auto& site : open.Sites(1)) {
        if (site.first_ != 4 || site.count_ != 4 || site.boundary_) {
            throw std::runtime_error("A single missing quad should have one inline opening");
        }
        for (const auto& vertex : site.Points()) {
            const auto found = std::ranges::any_of(cage->points_, [&](const auto& point) {
                const auto p = part.world_ * glm::vec4(point, 1.f);
                return vertex == InspectionSite::Point{p.x, p.y, p.z};
            });
            if (!found) {
                throw std::runtime_error("World-space edge marker missed its source");
            }
        }
    }
    {
        auto pair     = std::make_shared<Cage>();
        pair->points_ = {
            {-3, -2,  0},
            { 3, -2,  0},
            { 0,  3,  0},
            { 0,  0, -2},
            { 0,  0,  2},
            { 0,  4,  0}
        };
        pair->corners_      = {0, 1, 2, 3, 4, 5};
        pair->offsets_      = {0, 3, 6};
        const auto crossing = InspectPart({.cage_ = pair}, false, false);
        const auto sites    = crossing.Sites(2);
        if (sites.size() != 1 || sites.front().first_ != 3 || sites.front().count_ != 6 ||
            sites.front().Bounds()[0][2] != -2 || sites.front().Bounds()[1][2] != 2) {
            throw std::runtime_error("Intersection marker did not preserve the two crossing faces");
        }
    }
    {
        // A duplicate face must not erase known defects or authorize a partial repair.
        auto       damaged = std::make_shared<Cage>(*cage);
        const auto face    = cage->Face(0);
        damaged->corners_.insert(damaged->corners_.end(), face.begin(), face.end());
        damaged->offsets_.push_back(static_cast<uint32_t>(damaged->corners_.size()));
        auto duplicate     = part;
        duplicate.cage_    = damaged;
        const auto partial = InspectPart(duplicate, true, true);
        if (!partial.partial_ || partial.complete_ || partial.clean_ || !partial.topology_ ||
            partial.CanCleanCollapsed() || PreviewCleanup(duplicate, partial).candidate_ ||
            partial.candidate_ || partial.openings_ || partial.Sites(0).empty() ||
            partial.Sites(1).empty()) {
            throw std::runtime_error(
                "Partial inspection lost findings or certified an unchecked mesh");
        }
        const auto unreadable = InspectPart({}, false, false);
        if (unreadable.partial_ || unreadable.complete_ || unreadable.clean_) {
            throw std::runtime_error("Unreadable mesh reported as inspected");
        }
    }
    if (InspectPart(part, true, false).candidate_) {
        throw std::runtime_error("Intentional opening closed");
    }
    if (Reconstruct(part, 2, false).error_ != Reconstruction::Error::OPEN ||
        !Reconstruct(part, 2, true).candidate_) {
        throw std::runtime_error("Open voxel policy");
    }
    if (Reconstruct(part, 1, true, {}, true).candidate_) {
        throw std::runtime_error("Flood fill leaked");
    }
    const auto capped = InspectPart(part, true, true);
    if (!capped.candidate_ || !capped.inferred_faces_ || capped.openings_ != 1 ||
        !capped.rechecked_ || !capped.rechecked_->complete_ || !capped.rechecked_->clean_ ||
        capped.rechecked_->candidate_ || !capped.difference_) {
        throw std::runtime_error("Unable to close cube");
    }
    /*
     * The repair backend can represent the same patch as a quad or two triangles.
     * Its indices must resolve against the returned, mirrored candidate cage.
     */
    std::size_t triangles = 0;
    for (const auto id : *capped.inferred_faces_) {
        const auto& result = *capped.candidate_->cage_;
        if (std::size_t(id) + 1 >= result.offsets_.size() || result.Face(id).size() < 3) {
            throw std::runtime_error("New patch references a missing polygon");
        }
        triangles += result.Face(id).size() - 2;
    }
    if (triangles != 2) {
        throw std::runtime_error("One missing quad must add two visible triangles");
    }
    if (const auto path = std::getenv("SR3D_SCENE_FIXTURE")) {
        const auto document = LoadProject(path).value();
        if (document.empty()) {
            throw std::runtime_error("Native document not readable");
        }
        auto rebuilt = Reconstruct(document.front(), 2, true);
        std::cerr << "Native pitch " << rebuilt.spacing_ << " status " << int(rebuilt.error_)
                  << std::endl;
        if (!rebuilt.candidate_) {
            throw std::runtime_error("Native scene remesh");
        }
        std::cerr << rebuilt.candidate_->cage_->points_.size() << " rebuilt vertices" << std::endl;
        auto filled = Reconstruct(document.front(), 2, true, {}, true);
        if (!filled.candidate_) {
            throw std::runtime_error("Native flood fill remesh");
        }
        std::cerr << "Native fill " << filled.candidate_->cage_->points_.size() << " vertices, "
                  << filled.spacing_ << " mm" << std::endl;
    }
    if (const auto fixture = std::getenv("SR3D_VOXEL_FIXTURE")) {
        auto model = LoadModel(fixture);
        if (!model.geometry_) {
            throw std::runtime_error(model.error_);
        }
        auto data = std::make_shared<Cage>();
        for (auto& v : model.geometry_->Vertices()) {
            auto p = v.position_;
            data->points_.emplace_back(p.x_, p.y_, p.z_);
        }
        ReadPolygons(*data, *model.source_);
        std::cerr << "Testing " << fixture << " with " << data->points_.size()
                  << " vertices, width " << model.extents_[0] << " mm\n";
        auto rebuilt = Reconstruct({.cage_ = data}, 2, true);
        std::cerr << "Resolution " << rebuilt.spacing_ << " mm; status " << int(rebuilt.error_)
                  << "\n";
        if (!rebuilt.candidate_) {
            throw std::runtime_error("Fixture remesh");
        }
        std::cerr << rebuilt.candidate_->cage_->points_.size() << " rebuilt vertices\n";
        auto filled = Reconstruct({.cage_ = data}, 2, true, {}, true);
        if (!filled.candidate_) {
            throw std::runtime_error("Solid fixture remesh");
        }
        if (std::filesystem::path(fixture).filename() == "cloud.stl" &&
            (filled.spacing_ != 2.f || rebuilt.spacing_ != 2.f)) {
            throw std::runtime_error("Lost requested pitch");
        }
        std::cerr << "Flood fill " << filled.candidate_->cage_->points_.size() << " vertices, "
                  << filled.spacing_ << " mm\n";
    }
    std::cout << "World export and inspection checks passed\n";
    Plate(false);
    Plate(true);
    Plate(false, true);
    Mask();
    std::cout << "Sculpt surface and subdivision checks passed\n";
}
