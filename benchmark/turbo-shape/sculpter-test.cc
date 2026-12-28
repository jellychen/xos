/**
 * @file sculpter-test.cc
 * @brief Checks sculpt presets, symmetry, manifold preservation and exact history restoration.
 */

#include "sculpter-reference.h"
#include "surface-state.h"
#include "surface-topology.h"

#include <sculpter/brushes/operations.h>
#include <sculpter/sculpter.h>
#include <sculpter/spatial/tiles.h>
#include <sculpter/stroke/frontier.h>
#include <sculpter/stroke/path.h>
#include <sculpter/adapter/bridge.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdio>
#include <deque>
#include <limits>
#include <random>
#include <set>
#include <stdexcept>
#include <stop_token>
#include <string>
#include <string_view>

namespace {

using namespace XOS::TS;
using namespace XOS::TS::Surface;
using namespace XOS::TS::Sculpter;
using namespace XOS::TS::Test;

/**
 * @brief Produces a centered, oriented sheet with optional smooth relief and color gradients.
 * @param cells Number of quads along each dimension.
 * @param relief Include a local summit, a valley and a color gradient.
 * @return Independently labeled mesh in [-1, 1] squared.
 */
std::shared_ptr<Mesh> Sheet(unsigned cells, bool relief) {
    auto mesh = MakeSample(SampleKind::SHEET, cells, cells, false, 0);
    LabelSurface(*mesh, cells);
    VertexProperty<glm::vec3> colors;
    if (relief) {
        colors = mesh->AddVertexProperty<glm::vec3>("v:topo:color");
    }
    for (auto vertex : mesh->Vertices()) {
        const auto   point = mesh->GetPosition(vertex);
        const double x = 2 * point[0] - 1, y = 2 * point[1] - 1;
        const double z = relief ? 0.04 * std::cos(10 * x) * std::cos(8 * y) : 0;
        mesh->SetPosition(vertex, Point(x, y, z));
        if (relief) {
            colors.Set(vertex, glm::vec3(0.5 + 0.4 * x, 0.5 + 0.4 * y, 0.5 + 5 * z));
        }
    }
    return mesh;
}

/**
 * @brief Adds the brush-specific properties to the independent topology and position record.
 * @param mesh Labeled fixture.
 * @return Complete ordered word sequence for exact rollback verification.
 */
std::vector<uint32_t> State(const Mesh& mesh) {
    auto       words   = SurfaceState(mesh);
    const auto colors  = mesh.GetVertexProperty<glm::vec3>("v:topo:color");
    const auto mask    = mesh.GetVertexProperty<float>("v:sculpt:mask");
    const auto groups  = mesh.GetFaceProperty<int>("f:sculpt:set");
    const auto base    = mesh.GetVertexProperty<Point>("v:sculpt:base");
    const auto corners = mesh.GetHalfedgeProperty<glm::vec2>("h:topo:uv");
    for (auto vertex : mesh.Vertices()) {
        if (mask) {
            words.push_back(std::bit_cast<uint32_t>(mask[vertex]));
        }
        for (int axis = 0; axis < 3; ++axis) {
            if (colors) {
                words.push_back(std::bit_cast<uint32_t>(colors[vertex][axis]));
            }
            if (base) {
                words.push_back(std::bit_cast<uint32_t>(static_cast<float>(base[vertex][axis])));
            }
        }
    }
    if (groups) {
        for (auto face : mesh.Faces()) {
            words.push_back(static_cast<uint32_t>(groups[face]));
        }
    }
    if (corners) {
        for (auto side : mesh.Halfedges()) {
            words.push_back(std::bit_cast<uint32_t>(corners[side].x));
            words.push_back(std::bit_cast<uint32_t>(corners[side].y));
        }
    }
    return words;
}

/**
 * @brief Runs every catalog entry on nontrivial data and checks its effect and all history paths.
 */
void CheckCatalog() {
    std::set<std::string_view> names, families;
    const auto                 root      = Sheet(24, true);
    const auto                 rootState = State(*root);
    uint64_t                   digest    = 0;
    for (const auto& preset : Presets()) {
        const auto tool     = preset.tool_;
        const bool boundary = tool == Tool::BOUNDARY || tool == Tool::TWIST_BOUNDARY_CLOTH ||
                              tool == Tool::BEND_BOUNDARY_CLOTH;
        RequireSurface(
            names.insert(preset.name_).second && FindPreset(preset.name_) == &preset &&
                &Presets()[static_cast<size_t>(tool)] == &preset,
            "Ambiguous preset name or enum");
        families.insert(preset.family_);

        auto    mesh = root->MakeSnapshot();
        Session session(mesh);
        Sample  sample{
             {  0.0, boundary ? -1.0 : 0.0,   0.0},
             {  0.0,                   0.0,   1.0},
             {0.025,                 0.012, 0.018},
             0.75, 0.13
        };
        Brush brush(tool, 0.45);
        brush.strength_ = 0.3;
        brush.detail_   = 0.06;
        if (tool == Tool::GRAB_SILHOUETTE) {
            sample.normal_ = {1, 0, 0};
        }
        if (tool == Tool::ERASE_DISPLACEMENT || tool == Tool::SMEAR_DISPLACEMENT) {
            RequireSurface(
                session.Apply(Brush(Tool::DRAW, 0.3), sample), "Unable to seed displacement");
        }

        const auto before   = State(*mesh);
        const auto snapshot = session.TakeSnapshot();
        if (!session.Apply(brush, sample)) {
            throw std::runtime_error(
                "Preset rejected its valid sample: " + std::string(preset.name_));
        }
        const auto after = State(*mesh);
        RequireSurface(before != after && mesh->IsManifoldSurface(), "Preset made no valid edit");
        CheckTopology(*mesh, 1, 1);
        digest = digest * 65537 + SurfaceDigest(after);
        RequireSurface(session.Undo() && State(*mesh) == before, "Undo altered a column");
        RequireSurface(session.Redo() && State(*mesh) == after, "Redo did not reproduce output");
        RequireSurface(
            session.Rollback(snapshot) && State(*mesh) == before,
            "Checkpoint did not restore the exact input");
        RequireSurface(session.Undo() && State(*mesh) == after, "Rollback could not be undone");
    }
    RequireSurface(
        names.size() == 63 && families.size() == 31 && !FindPreset("unknown") &&
            FindPreset("Grab Planar Cloth ") && State(*root) == rootState,
        "Missing catalog entry or damaged shared root");
    std::printf(
        "presets=%zu types=%zu digest=%llu\n",
        names.size(),
        families.size(),
        static_cast<unsigned long long>(digest));
}

/**
 * @brief Checks all eight reflections, seam attenuation and a translated plane.
 */
void CheckSymmetry() {
    auto    mesh = Sheet(32, false);
    Session session(mesh);
    Brush   brush(Tool::DRAW, 0.5);
    brush.mirror_ = {true, true, false};
    const Sample sample{
        {0.125, 0.125, 0}
    };
    RequireSurface(session.Apply(brush, sample), "Overlapping symmetry stroke failed");
    for (unsigned y = 0; y <= 32; ++y) {
        for (unsigned x = 0; x <= 32; ++x) {
            const auto z = mesh->GetPosition(Vertex(33 * y + x))[2];
            RequireSurface(
                z == mesh->GetPosition(Vertex(33 * y + 32 - x))[2] &&
                    z == mesh->GetPosition(Vertex(33 * (32 - y) + x))[2] && z >= 0 && z <= 0.125,
                "Unequal mirror weights or seam buildup");
        }
    }
    RequireSurface(session.Undo(), "Missing mirror history");
    brush.origin_ = {0.25, 0.0, 0.0};
    RequireSurface(
        session.Apply(
            brush,
            Sample{
                {0.25, 0, 0}
    }) &&
            mesh->GetPosition(Vertex(16 * 33 + 20))[2] == 0.125f,
        "Coincident reflections multiplied the brush");
    RequireSurface(session.Undo(), "Cannot restore for mirrored drag");
    brush           = Brush(Tool::GRAB, 0.4);
    brush.mirror_.x = true;
    brush.strength_ = 1.0;
    RequireSurface(
        session.Apply(
            brush,
            Sample{
                {0.5, 0, 0},
                {},
                {0.0625, 0, 0.25}
    }),
        "Reflected grab failed");
    const auto left  = mesh->GetPosition(Vertex(16 * 33 + 8));
    const auto right = mesh->GetPosition(Vertex(16 * 33 + 24));
    RequireSurface(
        left[0] == -0.5625f && right[0] == 0.5625f && left[2] == right[2],
        "Grab vector did not reflect");

    /*
     * The eight octants of a torus receive corresponding copies, including Z.
     */
    auto       solid = MakeSample(SampleKind::TORUS, 32, 16, true, 0);
    const auto old   = solid->MakeSnapshot();
    Session    solidSession(solid);
    brush         = Brush(Tool::INFLATE, 0.25);
    brush.mirror_ = {true, true, true};
    const auto p  = solid->GetPosition(Vertex(4 * 32 + 4));
    RequireSurface(
        solidSession.Apply(
            brush,
            Sample{
                {p[0], p[1], p[2]}
    }),
        "Eight-way mirror failed");
    size_t moved = 0;
    for (auto v : solid->Vertices()) {
        moved += old->GetPosition(v)[2] != solid->GetPosition(v)[2];
    }
    RequireSurface(moved == 8 && solid->IsManifoldSurface(true), "Lost reflected copies");
    CheckTopology(*solid, 0, 0);
}

/**
 * @brief Exercises mixed mask, geometry, manual branch and dynamic limit operations.
 */
void CheckBoundedBranches() {
    auto       mesh = Sheet(8, false);
    Session    session(mesh, 4);
    const auto capture = [&] { return std::pair{State(*mesh), session.GetMaskMode()}; };
    using Record       = decltype(capture());
    std::deque<Record>                       past, future;
    std::vector<std::pair<Snapshot, Record>> saved;
    std::mt19937                             random(0x8071u);
    size_t                                   limit = 4;
    for (size_t i = 0; i < 4096; ++i) {
        const auto before   = capture();
        auto       expected = before;
        bool       applied  = false;
        switch (random() % 10) {
        case 0: {
            limit = random() % 12;
            session.SetHistoryLimit(limit);
            while (past.size() + future.size() > limit) {
                (past.size() > future.size() ? past : future).pop_front();
            }
            break;
        }
        case 1:
        case 2: {
            const bool undo = random() % 2;
            auto&      from = undo ? past : future;
            auto&      to   = undo ? future : past;
            RequireSurface(
                (undo ? session.Undo() : session.Redo()) == !from.empty(),
                "Incorrect history boundary");
            if (!from.empty()) {
                expected = from.back();
                from.pop_back();
                to.push_back(before);
            }
            break;
        }
        case 3: {
            if (saved.size() == 12) {
                saved.erase(saved.begin());
            }
            saved.emplace_back(session.TakeSnapshot(), before);
            break;
        }
        case 4: {
            if (!saved.empty()) {
                const auto& target = saved[random() % saved.size()];
                applied            = session.Rollback(target.first);
                expected           = target.second;
            }
            break;
        }
        case 5: {
            const auto mode = static_cast<MaskMode>(random() % 4);
            applied         = session.SetMaskMode(mode);
            expected.second = mode;
            break;
        }
        case 6: {
            applied = session.ClearMask();
            if (applied) {
                RequireSurface(!mesh->HasVertexProperty("v:sculpt:mask"), "Mask survived clearing");
                expected.first = State(*mesh);
            }
            break;
        }
        default: {
            Brush pen(i % 2 ? Tool::MASK : Tool::DRAW, .32);
            pen.invert_   = random() % 2;
            pen.strength_ = i % 2 ? .5 : .04;
            pen.mirror_   = {bool(i & 1), bool(i & 2), false};
            const Sample sample{
                {.25 * (int(random() % 5) - 2), .25, 0},
                {                            0,   0, 1}
            };
            applied = session.Apply(pen, sample);
            if (applied) {
                expected.first = State(*mesh);
            }
            break;
        }
        }
        if (applied) {
            future.clear();
            past.push_back(before);
            if (past.size() > limit) {
                past.pop_front();
            }
        }
        RequireSurface(
            session.HistoryLimit() == limit && session.UndoCount() == past.size() &&
                session.RedoCount() == future.size() && capture() == expected,
            "Bounded history diverged from the independent state log");
        CheckTopology(*mesh, 1, 1);
    }
}

/**
 * @brief Checks versioned masking, reversed stamps and trimming both sides of an undo cursor.
 */
void CheckMaskHistory() {
    auto         mesh = Sheet(16, false);
    Session      session(mesh, 8);
    const auto   initial = State(*mesh);
    const auto   saved   = session.TakeSnapshot();
    const Vertex center(8 * 17 + 8), neighbor(8 * 17 + 9);
    Brush        paint(Tool::MASK, .1);
    paint.strength_ = 1;
    const Sample sample{
        {0, 0, 0},
        {0, 0, 1}
    };
    RequireSurface(session.Apply(paint, sample), "Missing painted point");
    const auto painted = State(*mesh);
    const auto mask    = mesh->GetVertexProperty<float>("v:sculpt:mask");
    RequireSurface(mask && mask[center] == 1 && mask[neighbor] == 0, "Wrong mask coverage");

    /*
     * Selection changes alone are undoable. Switching sides must not rewrite weights.
     */
    RequireSurface(
        session.SetMaskMode(MaskMode::INSIDE) && !session.SetMaskMode(MaskMode::INSIDE) &&
            !session.SetMaskMode(static_cast<MaskMode>(99)),
        "Mode transition failed");
    const auto inside = session.TakeSnapshot();
    Brush      draw(Tool::DRAW, .5);
    draw.strength_ = .125;
    RequireSurface(
        session.Apply(draw, sample) && mesh->GetPosition(center)[2] > 0 &&
            mesh->GetPosition(neighbor)[2] == 0 && session.Undo() && State(*mesh) == painted,
        "Inside selection leaked");
    RequireSurface(
        session.SetMaskMode(MaskMode::OUTSIDE) && !session.Redo() && session.Apply(draw, sample) &&
            mesh->GetPosition(center)[2] == 0 && mesh->GetPosition(neighbor)[2] > 0,
        "Outside selection leaked");
    RequireSurface(
        session.Rollback(inside) && State(*mesh) == painted &&
            session.GetMaskMode() == MaskMode::INSIDE && session.SetMaskMode(MaskMode::DISABLED),
        "Rollback did not restore mask mode");
    draw.invert_ = true;
    RequireSurface(
        session.Apply(draw, sample) && mesh->GetPosition(center)[2] < 0 &&
            mesh->GetPosition(neighbor)[2] < 0 && session.Undo() && State(*mesh) == painted,
        "Reverse relief or mask bypass failed");
    paint.invert_ = true;
    RequireSurface(
        session.Apply(paint, sample) &&
            mesh->GetVertexProperty<float>("v:sculpt:mask")[center] == 0 && session.Undo() &&
            State(*mesh) == painted,
        "Inverted mask did not erase");
    RequireSurface(
        session.ClearMask() && !session.ClearMask() && State(*mesh) == initial && session.Undo() &&
            State(*mesh) == painted && session.Redo() && State(*mesh) == initial,
        "Clear mask lost attributes");

    /*
     * Shrink while both branches contain versions. The nearest step on each
     * side survives. A disabled history must not keep any hidden redo steps.
     */
    session.SetHistoryLimit(0);
    RequireSurface(
        !session.UndoCount() && !session.RedoCount() && !session.Undo() && !session.Redo() &&
            session.Rollback(saved) && !session.Undo() &&
            session.GetMaskMode() == MaskMode::PROTECT,
        "Disabled history retained a version");
    session.SetHistoryLimit(6);
    std::vector<std::vector<uint32_t>> states{State(*mesh)};
    for (size_t i = 0; i < 6; ++i) {
        RequireSurface(session.Apply(draw, sample), "Cannot fill history");
        states.push_back(State(*mesh));
    }
    RequireSurface(
        session.Undo() && session.Undo() && State(*mesh) == states[4],
        "Missing history predecessor");
    session.SetHistoryLimit(3);
    RequireSurface(
        session.HistoryLimit() == 3 && session.UndoCount() == 2 && session.RedoCount() == 1 &&
            session.Redo() && State(*mesh) == states[5] && !session.Redo() && session.Undo() &&
            session.Undo() && session.Undo() && !session.Undo() && State(*mesh) == states[2],
        "Wrong versions survived shrinking");
    RequireSurface(
        session.BeginStroke(draw) && session.Dab(sample) &&
            !session.SetMaskMode(MaskMode::INSIDE) && !session.ClearMask(),
        "Busy mode accepted");
    const auto mid     = session.TakeSnapshot();
    const auto visible = State(*session.Preview());
    session.SetHistoryLimit(0);
    session.CancelStroke();
    RequireSurface(
        session.Rollback(mid) && State(*mesh) == visible && session.Rollback(inside) &&
            State(*mesh) == painted && session.GetMaskMode() == MaskMode::INSIDE && !session.Undo(),
        "Manual checkpoint did not survive shrinking");
    CheckTopology(*mesh, 1, 1);
}

/**
 * @brief Checks nearest ray hits on a concave polygon and on every visible topology version.
 */
void CheckRayAndRefinement() {
    auto                polygon = std::make_shared<Mesh>();
    std::vector<Vertex> ring;
    for (const auto p :
         {glm::vec2(0, 0),
          glm::vec2(2, 0),
          glm::vec2(2, 1),
          glm::vec2(1, 1),
          glm::vec2(1, 2),
          glm::vec2(0, 2)}) {
        ring.push_back(polygon->AddVertex(p.x, p.y, 0));
    }
    RequireSurface(polygon->AddFace(ring).IsValid(), "Missing concave fixture");
    Session    pick(polygon);
    const auto hit = pick.Raycast({.25, 1.75, 2}, {0, 0, -10});
    RequireSurface(
        hit && hit->distance_ == 2 && hit->face_ == Face(0) && hit->normal_.z == 1 &&
            !pick.Raycast({1.5, 1.5, 2}, {0, 0, -1}) && !pick.Raycast({.25, 1.75, 2}, {0, 0, 1}) &&
            !pick.Raycast({0, 0, 1}, {0, 0, 0}) &&
            !pick.Raycast({0, 0, 1}, {0, std::numeric_limits<double>::infinity(), 0}),
        "Ray accepted an invalid input, back half-line or concave cutout");

    /*
     * Both endpoints miss the brush. Its mirrored midpoints must be split, moved
     * and indexed in this very stamp, without changing the live preview parent.
     */
    auto       mesh   = Sheet(4, false);
    const auto before = State(*mesh);
    Session    session(mesh);
    Brush      brush(Tool::DRAW, .12);
    brush.dynamic_topology_ = true;
    brush.detail_           = .35;
    brush.mirror_.x         = true;
    brush.strength_         = .25;
    const Sample hitPoint{
        {.25, 0, 0},
        {  0, 0, 1}
    };
    const auto root = session.TakeSnapshot();
    RequireSurface(
        session.BeginStroke(brush) && session.Dab(hitPoint) && State(*mesh) == before,
        "Refinement escaped the private preview");
    const auto right   = session.Raycast({.25, 0, 1}, {0, 0, -1});
    const auto left    = session.Raycast({-.25, 0, 1}, {0, 0, -1});
    const auto preview = session.Preview();
    const auto mark    = session.TakeSnapshot();
    RequireSurface(
        right && left && right->point_.z > 0 &&
            std::abs(left->point_.z - right->point_.z) < 1.e-7 &&
            std::abs(glm::length(right->normal_) - 1) < 1.e-10 && preview->VerticesCount() > 25 &&
            preview->Available(right->face_) && session.EndStroke() && session.UndoCount() == 1,
        "Reflected split, preview picking or grouped commit failed");
    const auto refined = State(*preview);
    CheckTopology(*mesh, 1, 1);
    RequireSurface(
        session.Undo() && State(*mesh) == before && session.Redo() && State(*mesh) == refined,
        "Undo did not include refinement");
    const auto forward = session.Raycast({.25, 0, 1}, {0, 0, -2});
    RequireSurface(
        forward && forward->point_ == right->point_ && session.Rollback(root),
        "Redo lost indexed coordinates");
    const auto restored = session.Raycast({.25, 0, 1}, {0, 0, -1});
    RequireSurface(
        restored && restored->point_.z == 0 && session.Rollback(mark) && State(*mesh) == refined,
        "Refined checkpoint lost its spatial index");
    /*
     * The next midpoints are 0.125 units from the previous hit.
     */
    brush.detail_ = .08;
    brush.radius_ = .2;
    RequireSurface(session.Apply(brush, hitPoint), "Repeated adaptive stroke rejected");
    RequireSurface(mesh->FacesCount() > preview->FacesCount(), "Second generation missed an edge");
    CheckTopology(*mesh, 1, 1);
    RequireSurface(session.Undo() && State(*mesh) == refined, "Second generation undo mismatch");
    CheckTopology(*mesh, 1, 1);
    mesh->SetPosition(Vertex(0), Point(-1, -1, .1f));
    RequireSurface(!session.Raycast({.25, 0, 1}, {0, 0, -1}), "Stale query used a foreign index");
}

/**
 * @brief Compares all reflected octants, both directions and every history transition.
 */
void CheckAxisProducts() {
    auto mesh = MakeSample(SampleKind::TORUS, 32, 16, true, 0);
    LabelSurface(*mesh, 42);
    const auto   source  = mesh->MakeSnapshot();
    const auto   initial = State(*source);
    Session      session(mesh, 4);
    const auto   root = session.TakeSnapshot();
    const auto   p    = mesh->GetPosition(Vertex(4 * 32 + 4));
    const Sample sample{
        {p[0], p[1], p[2]},
        {   0,    0,    1}
    };
    for (unsigned axes = 0; axes < 8; ++axes) {
        Brush brush(Tool::DRAW, .25);
        brush.mirror_   = {bool(axes & 1), bool(axes & 2), bool(axes & 4)};
        brush.strength_ = .125;
        for (bool reverse : {false, true}) {
            brush.invert_ = reverse;
            RequireSurface(session.Apply(brush, sample), "Mirrored stamp failed");
            size_t moved = 0;
            for (auto vertex : mesh->Vertices()) {
                const auto& a = source->GetPosition(vertex);
                const auto& b = mesh->GetPosition(vertex);
                if (a[2] == b[2]) {
                    continue;
                }
                ++moved;
                RequireSurface(
                    a[0] == b[0] && a[1] == b[1] && ((b[2] - a[2]) * a[2] > 0) != reverse,
                    "Incorrect reflected direction");
            }
            RequireSurface(moved == (1u << std::popcount(axes)), "Wrong reflected vertex count");
            CheckTopology(*mesh, 0, 0);
            const auto result = State(*mesh);
            RequireSurface(
                session.Undo() && State(*mesh) == initial && session.Redo() &&
                    State(*mesh) == result && session.Rollback(root) && State(*mesh) == initial,
                "Axis history mismatch");
        }
    }
}

/**
 * @brief Checks previews, branching beyond history capacity, stale inputs and cancellation.
 */
void CheckHistory() {
    auto         mesh = Sheet(16, false);
    Session      session(mesh, 2);
    const auto   root    = State(*mesh);
    const auto   initial = session.TakeSnapshot();
    const Brush  brush(Tool::DRAW, 0.4);
    const Sample center{
        {0, 0, 0}
    };
    RequireSurface(session.BeginStroke(brush) && session.Dab(center), "Cannot start a stroke");
    const auto mid      = session.TakeSnapshot();
    const auto preview  = State(*session.Preview());
    auto       writable = session.Preview();
    writable->SetPosition(Vertex(0), Point(4, 4, 4));
    RequireSurface(
        State(*session.Preview()) == preview && State(*mesh) == root &&
            !session.BeginStroke(brush) && !session.Undo() && !session.Rollback(initial),
        "Preview leaked or history changed mid-stroke");
    RequireSurface(
        session.Dab(Sample{
            {0.25, 0, 0}
    }) &&
            session.EndStroke(),
        "Resampled stroke failed");
    const auto completed = State(*mesh);
    RequireSurface(
        session.Undo() && State(*mesh) == root && !session.Undo(),
        "One stroke generated multiple undo entries");
    RequireSurface(session.Redo() && State(*mesh) == completed, "Redo diverged");
    RequireSurface(session.Rollback(mid) && State(*mesh) == preview, "Mid-stroke capture mutated");
    RequireSurface(session.BeginStroke(brush) && session.Dab(center), "Cannot stage cancellation");
    session.CancelStroke();
    RequireSurface(
        State(*mesh) == preview && session.Undo() && State(*mesh) == completed,
        "Cancel touched the live version or history");
    RequireSurface(session.Apply(brush, center) && !session.Redo(), "Branch retained stale redo");
    for (int i = 0; i < 4; ++i) {
        RequireSurface(
            session.Apply(
                brush,
                Sample{
                    {0.5, 0, 0}
        }),
            "History fill failed");
    }
    RequireSurface(
        session.Undo() && session.Undo() && !session.Undo() && session.Rollback(initial) &&
            State(*mesh) == root,
        "History limit evicted an explicit snapshot");

    Session foreign(mesh);
    RequireSurface(
        !foreign.Rollback(initial) && !session.Rollback(Snapshot{}), "Accepted unrelated history");
    RequireSurface(session.BeginStroke(brush) && session.Dab(center), "Stale edit setup failed");
    mesh->GetVertexProperty<uint32_t>("v:sample").Set(Vertex(0), 9);
    const auto external = State(*mesh);
    RequireSurface(
        !session.EndStroke() && !session.Undo() && !session.Redo() && !session.Rollback(initial) &&
            !session.TakeSnapshot().IsValid() && !session.Preview() && State(*mesh) == external,
        "Stale session overwrote an external attribute edit");
}

/**
 * @brief Rejects collapsed, flipped, nonfinite, missed and protected edits atomically.
 */
void CheckRejections() {
    auto       mesh = Sheet(8, false);
    Session    session(mesh);
    const auto root = State(*mesh);
    Brush      brush(Tool::GRAB, 0.1);
    brush.strength_   = 1.0;
    const double nan  = std::numeric_limits<double>::quiet_NaN();
    const double huge = std::numeric_limits<double>::max();
    for (double x : {0.25, 0.4, nan, huge}) {
        RequireSurface(
            !session.Apply(
                brush,
                Sample{
                    {0, 0, 0},
                    {},
                    {x, 0, 0}
        }) &&
                State(*mesh) == root && !session.Undo(),
            "Invalid geometry was published");
    }
    brush                   = Brush(Tool::DRAW, 0.4);
    brush.front_faces_only_ = true;
    RequireSurface(
        !session.Apply(
            brush,
            Sample{
                {0, 0,  0},
                {0, 0, -1}
    }) &&
            !session.Apply(brush, Sample{{nan, 0, 0}}) &&
            !session.Apply(brush, Sample{{0, 0, 0}, {0, 0, 1}, {}, 0.0}),
        "Invalid or back-facing sample accepted");
    brush.front_faces_only_ = false;
    brush.lock_boundary_    = true;
    brush.radius_           = 0.1;
    RequireSurface(
        !session.Apply(
            brush,
            Sample{
                {-1, -1, 0}
    }) &&
            !session.Apply(brush, Sample{{100, 0, 0}}) && State(*mesh) == root,
        "Boundary protection or radius test failed");
    Brush mask(Tool::MASK, 0.1);
    RequireSurface(
        session.Apply(mask, Sample{}) && !session.Apply(brush, Sample{}),
        "Fully masked vertex moved");
    mask.strength_ = -1;
    RequireSurface(
        session.Apply(mask, Sample{}) && session.Apply(brush, Sample{}),
        "Erasing protection failed");
    auto invalid = mesh->MakeSnapshot();
    invalid->SetPosition(Vertex(0), invalid->GetPosition(Vertex(1)));
    bool rejected = false;
    try {
        Session broken(invalid);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    RequireSurface(rejected, "Accepted a degenerate starting mesh");
}

/**
 * @brief Verify dense reader ranges without letting an extra tile hide in an all-dirty mesh.
 * @throws std::runtime_error If a gap, word boundary or invalid bit is mishandled.
 * @throws std::bad_alloc If the synthetic index cannot be allocated.
 */
void CheckDirtyRuns() {
    /*
     * Give every source a private tile. Compare the merged dense and sparse
     * update to a slot-by-slot oracle, including a partial final word.
     */
    constexpr uint32_t count = 131;
    TileIndex          index;
    index.sources_.resize(count);
    for (uint32_t i = 0; i < count; ++i) {
        index.starts_.push_back(i);
        index.readers_.push_back(i);
    }
    index.starts_.push_back(count);
    const std::array<uint32_t, 2> sparse{45, 128};
    constexpr uint64_t            full = UINT64_MAX;
    for (uint64_t word : {uint64_t{0}, full, full << 47, full >> 13, full / 3, full ^ 0xf0800}) {
        std::array<uint64_t, 3> bits{word, ~word, 6};
        const auto              flags = index.Dirty(sparse, bits);
        for (uint32_t id = 0; id < count; ++id) {
            const bool changed = ((bits[id / 64] >> (id % 64)) & 1) || id == 45 || id == 128;
            RequireSurface(flags[id] == changed, "Dirty range changed an unrelated tile");
        }
    }

    /*
     * A valid run start must not mask a set bit just beyond the last vertex.
     */
    bool rejected = false;
    try {
        const std::array<uint64_t, 3> bits{0, 0, 15};
        (void)index.Dirty({}, bits);
    } catch (const std::out_of_range&) {
        rejected = true;
    }
    RequireSurface(rejected, "Dirty range accepted padding past the last source");
}

/**
 * @brief Cross-check compact incidence and tile readers against the editor's face traversal.
 */
void CheckSculptGeometry() {
    namespace Kernel = XOS::TS::Sculpter::Detail;
    for (bool triangles : {false, true}) {
        auto mesh = MakeSample(SampleKind::SHEET, 96, 96, triangles, 0);
        LabelSurface(*mesh, 96);
        auto frame = Kernel::ImportMesh(*mesh);
        for (auto v : mesh->Vertices()) {
            auto   fan = frame.rings_->Fan(v);
            size_t i   = 0;
            for (auto edge : mesh->Halfedges(v)) {
                RequireSurface(i < fan.size(), "Missing incidence");
                const auto c = fan[i++];
                RequireSurface(
                    frame.rings_->ToVertex(c) == mesh->ToVertex(edge) &&
                        c.first == mesh->GetFace(edge),
                    "Fan order or face changed");
                if (mesh->IsBoundary(v)) {
                    RequireSurface(
                        frame.rings_->RimEdge(v, c) == mesh->IsBoundary(mesh->GetEdge(edge)),
                        "Incorrect rim edge");
                }
            }
            RequireSurface(i == fan.size(), "Extra sculpt incidence");
        }
        auto         copy = frame;
        const Vertex untouched(8000);
        const auto*  old = &frame.GetPosition(untouched);
        RequireSurface(
            &frame.GetPosition(Vertex(0)) == &copy.GetPosition(Vertex(0)) &&
                copy.rings_ == frame.rings_,
            "Unedited version copied pages");
        copy.SetPosition(Vertex(0), Point(0, 0, 1));
        RequireSurface(
            &copy.GetPosition(untouched) == old && frame.GetPosition(Vertex(0))[2] == 0 &&
                copy.GetPosition(Vertex(0))[2] == 1,
            "COW isolation or page reuse failed");

        Session    session(mesh);
        const auto order = session.VertexOrder();
        RequireSurface(order && order == session.VertexOrder(), "Spatial order was rebuilt");
        const auto index     = TileIndex::Build(*mesh, *order);
        const auto generated = TileIndex::Build(*mesh);
        RequireSurface(
            index && generated && index->sources_.size() > 1 &&
                index->sources_ == generated->sources_ && index->indices_ == generated->indices_ &&
                index->readers_ == generated->readers_,
            "Tile partition drift");
        std::vector<std::vector<uint8_t>> expected(
            mesh->VerticesSize(), std::vector<uint8_t>(index->sources_.size()));
        for (size_t page = 0; page < index->sources_.size(); ++page) {
            for (auto id : index->sources_[page]) {
                for (auto f : mesh->Faces(Vertex(id))) {
                    for (auto corner : mesh->Vertices(f)) {
                        expected[corner.Index()][page] = 1;
                    }
                }
            }
        }
        std::vector<uint64_t> bits((mesh->VerticesSize() + 63) / 64);
        for (uint32_t id = 0; id < expected.size(); ++id) {
            bits[id / 64] = uint64_t{1} << (id % 64);
            RequireSurface(
                index->Dirty({&id, 1}) == expected[id] && index->Dirty({}, bits) == expected[id],
                "Changed vertex missed a dependent tile");
            bits[id / 64] = 0;
        }
        std::stop_source cancelled;
        cancelled.request_stop();
        auto bad = *order;
        bad[0]   = bad[1];
        RequireSurface(
            !TileIndex::Build(*mesh, bad) &&
                !TileIndex::Build(*mesh, *order, cancelled.get_token()),
            "Partial layout escaped");

        Brush      brush(Tool::DRAW, .12);
        const auto before = State(*mesh);
        RequireSurface(
            session.BeginStroke(brush) && session.Dab(Sample{
                                              {.5, .5, 0}
        }),
            "Native dab failed");
        const auto saved = session.TakeSnapshot();
        const auto first = State(*session.Preview());
        RequireSurface(
            session.Dab(Sample{
                {.51, .5, 0}
        }) &&
                session.EndStroke() && State(*mesh) != first,
            "Native version did not advance");
        const auto final = State(*mesh);
        RequireSurface(
            session.Rollback(saved) && State(*mesh) == first && session.Undo() &&
                State(*mesh) == final && session.Undo() && State(*mesh) == before &&
                session.Redo() && State(*mesh) == final && session.Redo() && State(*mesh) == first,
            "In-flight native snapshot did not restore exactly");
    }
}

/**
 * @brief Reject folds in both cached and uncached neighborhoods of the same dense stamp.
 */
void CheckDrawFans() {
    namespace Kernel         = XOS::TS::Sculpter::Detail;
    constexpr unsigned cells = 64;
    auto               mesh  = MakeSample(SampleKind::SHEET, cells, cells, true, 0);
    LabelSurface(*mesh, cells);
    const auto         baseline = State(*mesh);
    const auto         frame    = Kernel::ImportMesh(*mesh);
    Kernel::VertexTree tree(frame);
    Kernel::Footprint  patch;
    patch.draw_slots_.Resize(mesh->VerticesSize());
    Brush brush(Tool::DRAW, 1.);
    brush.strength_ = 1.;
    Sample sample{
        {.5, .5, 0}
    };
    sample.view_ = {0, 0, 1};
    const Vertex four(32 * (cells + 1) + 31);
    const Vertex eight(32 * (cells + 1) + 32);
    const Vertex rim(32 * (cells + 1));
    for (int pass = 0; pass < 2; ++pass) {
        sample.center_.x += .01;
        RequireSurface(
            patch.Prepare(frame, tree, brush, sample, false, &frame), "Dense Draw did not prepare");
        const auto* fan = patch.CachedFan(four);
        RequireSurface(
            fan && fan->count_ == 4 && !patch.CachedFan(eight) && !patch.CachedFan(rim),
            "Incomplete triangle ring cached");
        // A tangential displacement of one cell collapses an edge. Two cells flip a face.
        for (auto& hit : patch.draw_) {
            hit.weight_ = 0.;
        }
        patch.normal_ = {1, 0, 0};
        for (auto v : {four, eight, rim}) {
            auto& hit = patch.draw_[patch.draw_slots_.Get(v.Index())];
            for (double steps : {.25, 1., 2.}) {
                auto candidate   = frame;
                hit.weight_      = steps / cells;
                const bool valid = Kernel::Deform(candidate, frame, frame, frame.positions_, patch);
                RequireSurface(valid == (steps < 1.), "Incorrect face orientation test");
            }
            hit.weight_ = 0.;
        }
    }
    RequireSurface(State(*mesh) == baseline, "Private Draw candidate modified the source");
}

/**
 * @brief A fold on one side must reduce the whole reflected dab or reject it atomically.
 */
void CheckReflectedBackoff() {
    namespace Kernel         = XOS::TS::Sculpter::Detail;
    constexpr unsigned cells = 64;
    const auto         mesh  = MakeSample(SampleKind::SHEET, cells, cells, true, 0);
    const auto         frame = Kernel::ImportMesh(*mesh);
    const Vertex       left(32 * (cells + 1) + 16);
    const Vertex       right(32 * (cells + 1) + 48);
    const auto         a = Kernel::Position(frame, left);
    const auto         b = Kernel::Position(frame, right);
    for (double steps : {.25, 2., 10.}) {
        Kernel::Footprint patch;
        patch.brush_           = Brush(Tool::DRAW, 1.);
        patch.brush_.strength_ = 1.;
        patch.brush_.mirror_.x = true;
        patch.brush_.origin_   = (a + b) * .5;
        patch.normal_          = {1, 0, 0};
        patch.count_           = 2;
        patch.signs_[0]        = {1, 1, 1};
        patch.signs_[1]        = {-1, 1, 1};
        patch.centers_[0]      = a;
        patch.centers_[1]      = b;
        for (unsigned side = 0; side < 2; ++side) {
            auto& hit          = patch.hits_.emplace_back();
            hit.vertex_        = side ? right : left;
            hit.point_         = patch.centers_[side];
            hit.weights_[side] = hit.sum_ = hit.peak_ = (side ? .25 : steps) / cells;
        }
        auto       candidate = frame;
        const bool ok        = Kernel::Deform(candidate, frame, frame, frame.positions_, patch);
        RequireSurface(ok == (steps < 10.), "Unexpected mirrored Draw retry outcome");
        if (ok) {
            /*
             * The two-cell step flips a face, one cell collapses it. At half
             * a cell both sides must retain the original displacement ratio.
             */
            const double factor = (steps == 2. ? .25 : 1.) / cells;
            RequireSurface(
                Kernel::Position(candidate, left).x == a.x + steps * factor &&
                    Kernel::Position(candidate, right).x == b.x - .25 * factor,
                "Reflected Draw changed the relative weights");
        }
        RequireSurface(
            Kernel::Position(frame, left) == a && Kernel::Position(frame, right) == b,
            "Mirrored retry mutated the input");
    }
}

/**
 * @brief Check cache retention across a backward drag, a rebuild and an empty stamp.
 * @param tree Original spatial index.
 * @param frame Frozen mesh used to construct an independent vertex order.
 */
void CheckBlockReuse(
    const XOS::TS::Sculpter::Detail::VertexTree& tree,
    const XOS::TS::Sculpter::Detail::SculptMesh& frame) {
    namespace Kernel       = XOS::TS::Sculpter::Detail;
    constexpr size_t width = Kernel::DrawBlock::kSize;
    Kernel::BlockSet blocks;
    blocks.ranges_ = {
        {    width, 2 * width},
        {3 * width, 4 * width}
    };
    RequireSurface(blocks.Bind(tree), "Missing initial block owners");

    /*
     * A backward drag requests a new block before the retained one. Only the
     * exiting block can supply storage, and none of its cached fans may survive.
     */
    const auto* retained                  = blocks.active_[0].get();
    const auto* recycled                  = blocks.active_[1].get();
    blocks.active_[0]->first_neighbor_[7] = 3;
    blocks.active_[1]->first_neighbor_.fill(5);
    blocks.ranges_ = {
        {    0,     width},
        {width, 2 * width}
    };
    const auto cold = [](const auto& block) {
        const auto& hints = block->first_neighbor_;
        return std::all_of(hints.begin(), hints.end(), [](auto hint) { return hint == 0; });
    };
    RequireSurface(
        blocks.Bind(tree) && blocks.active_.size() == 2 && blocks.active_[1].get() == retained &&
            blocks.active_[0].get() == recycled && retained->first_neighbor_[7] == 3 &&
            cold(blocks.active_[0]),
        "Backward stamp reused a live owner or inherited stale hints");

    /*
     * The same offsets can name different vertices after rebuilding the tree.
     */
    Kernel::VertexTree replacement(frame);
    RequireSurface(
        blocks.Bind(replacement) && std::all_of(blocks.active_.begin(), blocks.active_.end(), cold),
        "A replacement spatial order inherited old hints");
    blocks.ranges_.clear();
    RequireSurface(
        blocks.Bind(replacement) && blocks.active_.empty() && blocks.scratch_.empty(),
        "Empty stamp retained old blocks");
}

/**
 * @brief Check stable seed ties, empty tips and improvements within a single distance band.
 * @param tree Spatial tree of a regular unit sheet.
 * @param frame Frozen positions in the same order.
 */
void CheckReflectedSeeds(
    const XOS::TS::Sculpter::Detail::VertexTree& tree,
    const XOS::TS::Sculpter::Detail::SculptMesh& frame) {
    namespace Kernel = XOS::TS::Sculpter::Detail;

    /*
     * The half-cell offset creates an exact four-way tie across spatial blocks.
     * Compare against the ordinary ordered gather, including strict exclusion.
     */
    const glm::dvec3                           center(.5 - 1. / 512, .5 - 1. / 512, 0.);
    std::vector<Kernel::VertexTree::Candidate> hits;
    std::vector<size_t>                        visited;
    tree.Gather(frame, {&center, 1}, .003, {}, hits, visited);
    RequireSurface(
        hits.size() == 4 && tree.Nearest(frame, center, .003) == hits.front().first &&
            !tree.Nearest(frame, {.5, .5, 1.}, 1.).IsValid(),
        "Reflected seed tie or strict boundary differs from ordered gather");

    /*
     * Reaching the same vertex by a shorter route must revisit its outgoing
     * edges even if its first label was already drained in this band.
     */
    Kernel::Frontier      queue(1., 65536);
    constexpr double      infinity = std::numeric_limits<double>::infinity();
    std::array<double, 3> costs{infinity, infinity, infinity};
    const auto            offer = [&](Vertex v, double cost) {
        auto& best = costs[v.Index()];
        queue.Push(v, cost, best);
        best = cost;
    };
    offer(Vertex(0), .001);
    offer(Vertex(1), .0001);
    double best = 1.;
    queue.Drain([&](Vertex v) {
        const auto cost = costs[v.Index()];
        if (v == Vertex(1)) {
            offer(Vertex(0), cost + .0002);
        } else {
            best = std::min(best, cost);
        }
    });
    RequireSurface(best == .0001 + .0002, "Lost an improvement in the current distance band");

    /*
     * Two updates in the same future band should consume one ID. A move to
     * an earlier band leaves a stale ID that must not relax the vertex twice.
     */
    costs.fill(infinity);
    offer(Vertex(0), .7502);
    offer(Vertex(0), .7501);
    offer(Vertex(1), .75);
    offer(Vertex(1), .25);
    std::array<unsigned, 3> counts{};
    queue.Drain([&](Vertex v) {
        if (queue.Current(costs[v.Index()])) {
            ++counts[v.Index()];
        }
    });
    RequireSurface(counts[0] == 1 && counts[1] == 1, "Duplicate scheduled improvement");

    /*
     * Reusing a drained queue must include the closed upper endpoint.
     */
    offer(Vertex(2), 1.);
    size_t visits = 0;
    queue.Drain([&](Vertex v) {
        ++visits;
        RequireSurface(
            v == Vertex(2) && queue.Current(costs[v.Index()]), "Frontier leaked a previous mirror");
    });
    RequireSurface(visits == 1, "Frontier dropped the exact budget endpoint");

    /*
     * Schedule long chains in the band being read and in a future band.
     * The second drain must work after recycling all storage from the first.
     */
    constexpr unsigned kWave = 2049;
    std::stop_source   interrupted;
    for (unsigned id = 0; id < kWave; ++id) {
        queue.Push(Vertex(id), 0., infinity);
    }
    unsigned seen = 0;
    queue.Drain(
        [&](Vertex) {
            if (++seen == 1) {
                interrupted.request_stop();
            }
        },
        interrupted.get_token());
    RequireSurface(seen > 0 && seen <= 128, "Cancellation did not stop at a page boundary");

    /*
     * The cancelled queue must not leak unvisited IDs into subsequent tips.
     */
    for (unsigned pass = 0; pass < 2; ++pass) {
        unsigned next = 0;
        queue.Push(Vertex(0), 0., infinity);
        queue.Drain([&](Vertex v) {
            RequireSurface(v.Index() == next++, "Frontier changed order across page boundaries");
            if (v.Index() < kWave) {
                if (v.Index() + 1 < kWave) {
                    queue.Push(Vertex(v.Index() + 1), 0., infinity);
                }
                queue.Push(Vertex(v.Index() + kWave), 1., infinity);
            }
        });
        RequireSurface(next == 2 * kWave, "Lost a path when recycling a frontier page");
    }
}

/**
 * @brief Check dense spatial ownership, rejected folds and fallback to a compact stamp.
 */
void CheckDrawBlocks() {
    namespace Kernel         = XOS::TS::Sculpter::Detail;
    constexpr unsigned cells = 256;
    auto               mesh  = MakeSample(SampleKind::SHEET, cells, cells, true, 0);
    const auto         frame = Kernel::ImportMesh(*mesh);
    Kernel::VertexTree tree(frame);
    CheckBlockReuse(tree, frame);
    CheckReflectedSeeds(tree, frame);
    Kernel::Footprint patch;
    patch.draw_slots_.Resize(mesh->VerticesSize());
    Brush brush(Tool::DRAW, .30);
    brush.strength_ = 1.;
    Sample sample{
        {.5, .5, 0}
    };
    sample.view_ = {0, 0, 1};
    auto current = frame;
    for (double x : {.5, .57}) {
        sample.center_.x = x;
        RequireSurface(
            patch.Prepare(current, tree, brush, sample, false, &frame) && patch.blocks_.ready_,
            "Missing dense block traversal");
        auto candidate = current;
        RequireSurface(
            Kernel::Deform(candidate, current, frame, frame.positions_, patch),
            "Valid dense patch rejected");
        size_t count = 0;
        for (auto v : mesh->Vertices()) {
            const auto i       = v.Index();
            const auto changed = current.GetPosition(v)[2] != candidate.GetPosition(v)[2];
            const bool marked  = (patch.changed_bits_[i / 64] >> (i % 64)) & 1;
            RequireSurface(
                changed == marked && frame.GetPosition(v)[2] == 0,
                "Incorrect dirty membership or shared page write");
            count += changed;
        }
        RequireSurface(
            count > 0 && count == patch.changed_.size(), "Dense blocks duplicated a vertex");
        current = std::move(candidate);
    }
    sample.center_.x = .5;
    RequireSurface(
        patch.Prepare(frame, tree, brush, sample, false, &frame) && patch.blocks_.ready_,
        "Missing fold test block");
    // Move a single interior vertex past its neighbor in the tangent plane.
    const auto center = (cells / 2) * (cells + 1) + cells / 2;
    bool       found  = false;
    for (auto& block : patch.blocks_.active_) {
        for (auto i = block->first_; i < block->end_; ++i) {
            const auto v      = (*patch.blocks_.order_)[i];
            auto&      weight = block->weights_[i % Kernel::DrawBlock::kSize];
            if (v.Index() == center && weight > 0.) {
                weight = 1.;
                found  = true;
            } else {
                weight = 0.;
            }
        }
    }
    patch.normal_ = {1, 0, 0};
    RequireSurface(found, "Missing fold test vertex");
    auto rejected = frame;
    RequireSurface(
        !Kernel::Deform(rejected, frame, frame, frame.positions_, patch),
        "Dense block validation accepted a flipped triangle");
    brush.radius_ = .08;
    RequireSurface(
        patch.Prepare(frame, tree, brush, sample, false, &frame) && !patch.blocks_.ready_ &&
            !patch.draw_.empty(),
        "Compact stamp inherited a stale spatial block");
}

/**
 * @brief Exercises shared edge insertion and chart interpolation on a closed triangular shell.
 */
void CheckDensity() {
    auto mesh = MakeSample(SampleKind::TORUS, 32, 16, true, 0);
    LabelSurface(*mesh, 42);
    auto uv = mesh->AddHalfedgeProperty<glm::vec2>("h:topo:uv");
    for (auto h : mesh->Halfedges()) {
        uv.Set(h, glm::vec2(mesh->GetFace(h).Index(), mesh->ToVertex(h).Index()));
    }
    const auto original = State(*mesh);
    const auto count    = mesh->VerticesCount();
    Session    session(mesh);
    const auto root = session.TakeSnapshot();
    Brush      brush(Tool::DENSITY, 0.8);
    brush.detail_ = 100.;
    const Sample contact{
        {4, 0, 0}
    };
    RequireSurface(
        session.Apply(brush, contact) && mesh->VerticesCount() == count &&
            State(*mesh) != original && mesh->IsManifoldSurface(true),
        "Density relaxation failed");
    const auto relaxed = State(*mesh);
    RequireSurface(
        session.Undo() && State(*mesh) == original && session.Redo() && State(*mesh) == relaxed &&
            session.Undo() && State(*mesh) == original,
        "Relaxation broke history");
    brush.detail_   = 0.15;
    brush.mirror_.x = true;
    RequireSurface(
        session.Apply(
            brush,
            Sample{
                {4, 0, 0}
    }) &&
            mesh->VerticesCount() > count && mesh->IsManifoldSurface(true),
        "Local refinement damaged a solid");
    CheckTopology(*mesh, 0, 0);
    uv = mesh->GetHalfedgeProperty<glm::vec2>("h:topo:uv");
    for (auto face : mesh->Faces()) {
        const auto chart = uv[mesh->GetHalfedge(face)].x;
        for (auto h : mesh->Halfedges(face)) {
            RequireSurface(uv[h].x == chart, "UV seam crossed during refinement");
        }
    }
    const auto refined = State(*mesh);
    RequireSurface(
        session.Apply(
            Brush(Tool::DRAW, 0.6),
            Sample{
                {4, 0, 0}
    }) &&
            session.Undo() && State(*mesh) == refined && session.Rollback(root) &&
            State(*mesh) == original && session.Undo() && State(*mesh) == refined,
        "Topology history did not restore all chart values");
}

/**
 * @brief Protect rims, painted data and history during bidirectional detail editing.
 */
void CheckCoarsening() {
    auto mesh = MakeSample(SampleKind::SHEET, 32, 32, true, 0);
    LabelSurface(*mesh, 32);
    const auto rim = [](const Mesh& surface) {
        std::vector<std::array<double, 3>> points;
        for (auto v : surface.Vertices()) {
            if (surface.IsBoundary(v)) {
                const auto p = surface.GetPosition(v);
                points.push_back({p[0], p[1], p[2]});
            }
        }
        std::sort(points.begin(), points.end());
        return points;
    };
    const auto before   = State(*mesh);
    const auto boundary = rim(*mesh);
    const auto count    = mesh->VerticesCount();
    Session    session(mesh);
    Brush      brush(Tool::DENSITY, .4);
    brush.invert_ = true;
    brush.detail_ = .16;
    const Sample hit{
        {.5, .5, 0},
        { 0,  0, 1}
    };
    RequireSurface(session.BeginStroke(brush), "Cannot start coarsening");
    (void)session.Dab(hit);
    session.CancelStroke();
    RequireSurface(before == State(*mesh) && !session.Undo(), "Cancelled collapse changed history");
    RequireSurface(
        session.Apply(brush, hit) && mesh->VerticesCount() < count &&
            mesh->IsManifoldSurface(false) && rim(*mesh) == boundary,
        "Coarsening failed or removed the boundary");
    const auto after = State(*mesh);
    RequireSurface(
        session.Undo() && State(*mesh) == before && session.Redo() && State(*mesh) == after &&
            session.Undo(),
        "Broken coarsening history");
    brush.mirror_.x = true;
    RequireSurface(
        !session.Apply(brush, hit) && State(*mesh) == before,
        "Asymmetric contraction in mirror mode");
    brush.mirror_.x = false;
    auto guarded    = mesh->MakeSnapshot();
    guarded->AddVertexProperty<float>("v:sculpt:mask", 1.f);
    Session locked(guarded);
    RequireSurface(
        !locked.Apply(brush, hit) && guarded->VerticesCount() == count,
        "Collapsed masked geometry");
    auto seam = mesh->MakeSnapshot();
    seam->AddHalfedgeProperty<glm::vec2>("h:topo:uv", glm::vec2(0));
    Session chart(seam);
    RequireSurface(
        !chart.Apply(brush, hit) && seam->VerticesCount() == count, "Collapsed a protected chart");
}

/** @brief Only motion across the rim bends the connected interior. */
void CheckBoundaryBend() {
    auto    mesh = Sheet(32, false);
    Session session(mesh);
    Brush   brush(Tool::BOUNDARY, .55);
    brush.strength_ = .6;
    Sample hit{
        { 0, -1., 0},
        { 0,   0, 1},
        {.2,   0, 0}
    };
    const auto before = State(*mesh);
    RequireSurface(
        !session.Apply(brush, hit) && State(*mesh) == before,
        "Parallel motion stretched the boundary");
    hit.drag_ = {0, .15, 0};
    RequireSurface(session.Apply(brush, hit), "Cannot bend an open rim");
    bool interior = false;
    for (auto v : mesh->Vertices()) {
        const auto& p = mesh->GetPosition(v);
        if (!mesh->IsBoundary(v) && std::abs(p[2]) > 1.e-5) {
            interior = true;
        }
        RequireSurface(p[1] < -.4 || p[2] == 0., "Boundary influence escaped the local patch");
    }
    RequireSurface(
        interior && mesh->IsManifoldSurface(false) && session.Undo() && State(*mesh) == before,
        "Rim motion did not propagate safely");
}

/** @brief Test zero-travel gestures and mask accumulation without UI event processing. */
void CheckBuildup() {
    auto         mesh = Sheet(32, false);
    Session      session(mesh);
    const Sample hit{
        {0, 0, 0},
        {0, 0, 1}
    };
    for (const auto& preset : Presets()) {
        if (RequiresMotion(preset.tool_)) {
            RequireSurface(
                !session.Apply(Brush(preset.tool_, .5), hit),
                "Directional tool stamped before motion");
        }
    }
    Brush brush(Tool::MASK, .4);
    brush.strength_   = .5;
    const auto weight = [&]() {
        const auto mask = mesh->GetVertexProperty<float>("v:sculpt:mask");
        for (auto v : mesh->Vertices()) {
            const auto p = mesh->GetPosition(v);
            if (p[0] == 0 && p[1] == 0 && mask) {
                return mask[v];
            }
        }
        return -1.f;
    };
    RequireSurface(
        session.Apply(brush, hit) && weight() == .25f && session.Apply(brush, hit) &&
            weight() == .4375f,
        "Mask strength ignored existing paint");
    brush.invert_ = true;
    RequireSurface(
        session.Apply(brush, hit) && weight() == .328125f && session.Undo() && weight() == .4375f,
        "Inverted mask did not respect existing paint");
}

/**
 * @brief Compares the versioned index against an independent full-vertex scan after history jumps.
 */
void CheckSpatialHistory() {
    auto       mesh = Sheet(64, false);
    Session    session(mesh, 8);
    const auto root      = session.TakeSnapshot();
    const auto original  = State(*mesh);
    auto       reference = mesh->MakeSnapshot();
    Brush      brush(Tool::DRAW, 0.5);
    brush.strength_ = 0.15;
    for (unsigned i = 0; i < 128; ++i) {
        /*
         * Alternate larger parallel patches and small brushes crossing earlier edits.
         */
        brush.radius_  = i % 5 == 0 ? 0.75 : 0.125;
        const auto   x = (int((i * 53) % 49) - 24) / 32.0;
        const auto   y = (int((i * 31) % 49) - 24) / 32.0;
        const Sample sample{
            {x, y, 0},
            {0, 0, 1}
        };
        const auto before = mesh->MakeSnapshot();
        RequireSurface(session.Apply(brush, sample), "Spatial history stroke was rejected");
        for (auto vertex : reference->Vertices()) {
            auto         p  = reference->GetPosition(vertex);
            const double dx = p[0] - x, dy = p[1] - y;
            const double t =
                1.0 - std::sqrt(dx * dx + dy * dy + double(p[2]) * p[2]) / brush.radius_;
            if (t > 0.0) {
                p[2] += brush.strength_ * brush.strength_ * brush.radius_ * t * t * (3 - 2 * t);
                reference->SetPosition(vertex, p);
            }
        }
        if (i % 3 == 0) {
            RequireSurface(
                session.Undo() && mesh->SharesStateWith(*before) && session.Redo(),
                "Spatial history could not restore a shared parent");
        }
        for (auto vertex : mesh->Vertices()) {
            const auto& point    = mesh->GetPosition(vertex);
            const auto& expected = reference->GetPosition(vertex);
            RequireSurface(
                point[0] == expected[0] && point[1] == expected[1] &&
                    std::abs(point[2] - expected[2]) < 1e-7,
                "Incremental bounds missed or duplicated a point");
        }
    }
    CheckTopology(*mesh, 1, 1);
    RequireSurface(
        session.Rollback(root) && State(*mesh) == original,
        "Deep branch corrupted the initial state");

    /*
     * Projected grabs include both layers of a closed torus along the supplied direction.
     * The second sample must use the original footprint and total drag, not cumulative travel.
     */
    auto    torus  = MakeSample(SampleKind::TORUS, 32, 16, true, 0);
    auto    source = torus->MakeSnapshot();
    Session grab(torus);
    Brush   handle(Tool::GRAB_2D, 0.125);
    handle.strength_ = 1;
    RequireSurface(
        grab.BeginStroke(handle) &&
            grab.Dab(Sample{
                {   3, 0, 1},
                {   0, 0, 1},
                {0.01, 0, 0}
    }) &&
            grab.Dab(Sample{{5, 1, 2}, {0, 0, 1}, {0.04, 0, 0}}) && grab.EndStroke(),
        "Projected handle failed");
    for (auto vertex : torus->Vertices()) {
        const auto& p  = source->GetPosition(vertex);
        const auto  dx = double(p[0]) - 3.0, dy = double(p[1]);
        const auto  t = std::max(0.0, 1.0 - std::hypot(dx, dy) / handle.radius_);
        RequireSurface(
            std::abs(torus->GetPosition(vertex)[0] - (p[0] + 0.04 * t * t * (3 - 2 * t))) < 5e-7,
            "Projected selection diverged from brute force");
    }
    CheckTopology(*torus, 0, 0);
    std::printf(
        "spatial_history=%llu\n",
        static_cast<unsigned long long>(SurfaceDigest(State(*reference))));
}

/** @brief Verify the editor adapter with the same brush inputs as the Soup session. */
void Reference() {
    const auto root = Sheet(64, false);
    EmitSculptReference([&](const Brush& brush, const Sample& sample) {
        auto    mesh = root->MakeSnapshot();
        Session session(mesh);
        RequireSurface(session.Apply(brush, sample), "Reference brush failed");
        CheckTopology(*mesh, 1, 1);
        const auto mask = mesh->GetVertexProperty<float>("v:sculpt:mask");
        for (auto vertex : mesh->Vertices()) {
            const auto& p = mesh->GetPosition(vertex);
            std::printf("%.9g,%.9g,%.9g\n", p[0], p[1], mask ? mask[vertex] : p[2]);
        }
    });
}

/**
 * @brief Stretch an open fabric patch in both directions, preserving its pins and history.
 */
void CheckClothStrain() {
    for (bool invert : {false, true}) {
        auto         mesh = Sheet(48, false);
        const Vertex probe(24 * 49 + 30);
        const Vertex pin(24 * 49 + 18);
        auto         mask = mesh->AddVertexProperty<float>("v:sculpt:mask", 0.f);
        mask.Set(pin, 1.f);
        const auto before   = State(*mesh);
        const auto original = mesh->MakeSnapshot();
        Session    session(mesh);
        Brush      brush(Tool::EXPAND_CONTRACT_CLOTH, .55);
        brush.strength_ = .6;
        brush.invert_   = invert;
        const Sample sample{
            {0., 0., 0.},
            {0., 0., 1.}
        };
        auto invalid      = brush;
        invalid.strength_ = std::numeric_limits<double>::quiet_NaN();
        RequireSurface(
            !session.Apply(invalid, sample) && State(*mesh) == before && !session.Undo(),
            "Invalid fabric strain consumed history");
        RequireSurface(session.Apply(brush, sample), "Fabric strain had no effect");
        const auto dx = mesh->GetPosition(probe)[0] - original->GetPosition(probe)[0];
        RequireSurface((invert ? -dx : dx) > 0., "Fabric moved against the applied strain");
        /*
         * In this regular interior the radial motion should be smaller than the maximum
         * stretch of a single edge. A second radial impulse overwhelms that correction.
         */
        constexpr double pitch = 2. / 48.;
        RequireSurface(
            std::abs(dx) < pitch * .1 * brush.strength_,
            "Fabric strain also applied a direct radial impulse");
        for (auto v : mesh->Vertices()) {
            const auto a = original->GetPosition(v);
            const auto b = mesh->GetPosition(v);
            RequireSurface(b[2] == 0., "Flat fabric acquired out-of-plane motion");
            if (v == pin || a[0] * a[0] + a[1] * a[1] >= brush.radius_ * brush.radius_) {
                RequireSurface(a == b, "Fabric constraint moved a pinned vertex");
            }
        }
        CheckTopology(*mesh, 1, 1);
        const auto after = State(*mesh);
        RequireSurface(session.Undo() && State(*mesh) == before, "Cannot undo fabric strain");
        std::stop_source interrupted;
        RequireSurface(session.BeginStroke(brush) && session.Dab(sample), "Fabric preview failed");
        interrupted.request_stop();
        RequireSurface(!session.Dab(sample, interrupted.get_token()), "Cancelled fabric stamp ran");
        session.CancelStroke();
        RequireSurface(
            State(*mesh) == before && session.Redo() && State(*mesh) == after,
            "Interrupted fabric stroke consumed redo");
    }
}

/**
 * @brief Verify that sampling density and ray normalization do not change a tablet gesture.
 */
void CheckRaySpacing() {
    const auto replay = [](Tool tool, unsigned segments, const auto& pointer) {
        auto       mesh     = Sheet(48, false);
        const auto original = State(*mesh);
        Session    session(mesh);
        Brush      brush(tool, .25);
        brush.strength_ = .15;
        StrokeOptions options;
        options.spacing_         = .46;
        options.pressure_radius_ = true;
        unsigned   index         = 0;
        unsigned   changes       = 0;
        const auto next          = [&]() -> std::optional<StrokeRay> {
            if (index > segments) {
                return {};
            }
            return pointer(double(index++) / segments);
        };
        const auto watch = [&](StrokeEvent event) { changes += event == StrokeEvent::CHANGED; };
        RequireSurface(
            ApplyRayStroke(session, brush, next, options, watch) == StrokeResult::COMMITTED &&
                changes > 1,
            "Expected a continuous ray stroke");
        CheckTopology(*mesh, 1, 1);
        const auto final = State(*mesh);
        RequireSurface(
            session.Undo() && State(*mesh) == original && !session.Undo() && session.Redo() &&
                State(*mesh) == final,
            "Ray stroke history differs");
        return std::pair{mesh, changes};
    };
    const auto compare = [](const auto& left, const auto& right) {
        RequireSurface(left.second == right.second, "Input frequency changed dab count");
        for (auto v : left.first->Vertices()) {
            const auto a = left.first->GetPosition(v);
            const auto b = right.first->GetPosition(v);
            for (int axis = 0; axis < 3; ++axis) {
                RequireSurface(
                    std::abs(a[axis] - b[axis]) < 1.e-8,
                    "Pointer report rate or ray normalization changed geometry");
            }
        }
    };
    for (auto tool : {Tool::DRAW, Tool::CLAY, Tool::CLAY_STRIPS}) {
        for (bool descending : {false, true}) {
            for (float pixels : {0.f, 6.f}) {
                const auto ramp = [=](double f) {
                    StrokeRay ray;
                    ray.origin_    = {f - .5, 0., 1.};
                    ray.direction_ = {0., 0., -1.};
                    ray.offset_    = {.25, 0., 0.};
                    ray.pixels_    = pixels;
                    ray.pressure_  = float(.25 + .75 * (descending ? 1. - f : f));
                    return ray;
                };
                compare(replay(tool, 1, ramp), replay(tool, 128, ramp));
            }
        }
    }

    /*
     * The force rises faster than the pointer travels in the middle segment.
     * The first crossing occurs at the minimum radius, before the end of the ramp.
     */
    const auto rapid = [](double f) {
        StrokeRay  ray;
        const auto t   = std::clamp(f * 4. - 1., 0., 1.);
        const auto x   = .046875 * std::min(f, .25) + t / 32. + std::max(f - .5, 0.);
        ray.origin_    = {x - .25, 0., 1.};
        ray.direction_ = {0., 0., -1.};
        ray.offset_    = {.25, 0., 0.};
        ray.pressure_  = float(.25 + .75 * t);
        return ray;
    };
    compare(replay(Tool::CLAY, 4, rapid), replay(Tool::CLAY, 128, rapid));

    const auto oblique = [](double f) {
        StrokeRay ray;
        ray.perspective_ = true;
        ray.origin_      = {0., 0., 1.};
        ray.direction_   = {f * .75, 0., -1.};
        ray.offset_      = {.25, 0., 0.};
        return ray;
    };
    const auto unit = [&](double f) {
        auto ray       = oblique(f);
        ray.direction_ = glm::normalize(ray.direction_);
        return ray;
    };
    compare(replay(Tool::DRAW, 1, oblique), replay(Tool::DRAW, 1, unit));
    compare(replay(Tool::DRAW, 1, oblique), replay(Tool::DRAW, 128, unit));
    const auto missing = [&](double f) {
        auto ray = rapid(f);
        if (f >= .5) {
            ray.pressure_ = std::numeric_limits<float>::quiet_NaN();
        }
        return ray;
    };
    compare(replay(Tool::DRAW, 4, rapid), replay(Tool::DRAW, 4, missing));
}

/**
 * @brief Checks event-rate independence and continuous coverage of sparse pointer strokes.
 */
void CheckStrokeSpacing() {
    auto       sparse  = Sheet(48, false);
    auto       dense   = sparse->MakeSnapshot();
    const auto initial = State(*sparse);
    Session    left(sparse), right(dense);
    Brush      brush(Tool::DRAW, .125);
    brush.strength_ = .04;
    std::array<Sample, 17> samples;
    for (size_t i = 0; i < samples.size(); ++i) {
        samples[i].center_   = {-.5 + double(i) / 16, 0, 0};
        samples[i].normal_   = {0, 0, 1};
        samples[i].pressure_ = .5 + double(i) / 32;
    }
    const std::array endpoints{samples.front(), samples.back()};
    RequireSurface(
        left.ApplyStroke(brush, endpoints) && right.ApplyStroke(brush, samples),
        "Arc length stroke failed");
    RequireSurface(State(*sparse) == State(*dense), "Pointer rate changed brush output");
    size_t raised = 0;
    for (auto v : sparse->Vertices()) {
        const auto p = sparse->GetPosition(v);
        if (std::abs(p[0]) <= .5 && p[1] == 0) {
            RequireSurface(p[2] > 0, "Gap between resampled stamps");
            ++raised;
        }
    }
    RequireSurface(
        raised >= 23 && left.Undo() && State(*sparse) == initial && !left.Undo(),
        "Resampled path must have one undo step");
    samples[4].pressure_ = -1;
    RequireSurface(
        !left.ApplyStroke(brush, samples) && !left.ApplyStroke(brush, endpoints, 0) &&
            State(*sparse) == initial && left.Redo(),
        "Stroke rejection consumed history");
}
}

/**
 * @brief Runs preset, geometry and version checks without a rendering context.
 * @param argc Argument count including the executable.
 * @param argv Optional --reference for machine-readable brush samples.
 * @return Zero when every check succeeds.
 */
int main(int argc, char** argv) {
    if (argc == 2 && std::string_view(argv[1]) == "--reference") {
        Reference();
        return 0;
    }
    CheckCatalog();
    CheckSymmetry();
    CheckMaskHistory();
    CheckBoundedBranches();
    CheckRayAndRefinement();
    CheckAxisProducts();
    CheckHistory();
    CheckRejections();
    CheckDrawFans();
    CheckReflectedBackoff();
    CheckDrawBlocks();
    CheckDirtyRuns();
    CheckSculptGeometry();
    CheckDensity();
    CheckCoarsening();
    CheckBoundaryBend();
    CheckBuildup();
    CheckSpatialHistory();
    CheckStrokeSpacing();
    CheckRaySpacing();
    CheckClothStrain();
    std::puts("symmetry, history, invalid inputs, density and UV charts verified");
}
