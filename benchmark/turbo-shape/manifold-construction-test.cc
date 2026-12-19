/**
 * @file manifold-construction-test.cc
 * @brief Independent checks on admissible disk edits, constrained motion and contact solids.
 */

#include "check-surface.h"
#include "surface-sample.h"
#include "surface-state.h"
#include "surface-topology.h"

#include <surface/embedded/shapes.h>
#include <surface/operator/edge/op.h>
#include <surface/operator/face/op.h>
#include <surface/operator/vertex/op.h>
#include <surface/operator/vertex/op-chamfer-context.h>
#include <surface/operator/vertex/op-expand-and-shrink-context.h>
#include <surface/operator/vertex/op-extrusion-face-context.h>

#include <algorithm>
#include <array>
#include <cstdio>
#include <limits>
#include <string>

namespace {
using namespace XOS::TS;
using namespace XOS::TS::Surface;
using namespace XOS::TS::Test;

/**
 * @brief Exercises sparse requests straddling shared pages and multiple pending snapshots.
 */
void CheckMotionPages() {
    auto mesh = MakeSample(SampleKind::SHEET, 48, 32, false, 0);
    LabelSurface(*mesh, 91);
    const auto    original = SurfaceState(*mesh);
    const auto    root     = mesh->MakeSnapshot();
    VertexOps::OP edit(mesh);

    /*
     * The final request for a repeated handle must win even across the end of
     * the inline buffer. A late invalid handle must not publish earlier writes.
     */
    const std::array selection{
        Vertex(0),
        Vertex(511),
        Vertex(512),
        Vertex(513),
        Vertex(8),
        Vertex(128),
        Vertex(869),
        Vertex(1024),
        Vertex(1488),
        Vertex(0)};
    auto invalid   = selection;
    invalid.back() = Vertex();
    RequireSurface(
        !edit.NoiseGaussian(invalid.data(), invalid.size(), .2f, .01f) &&
            !edit.NoiseGaussian(.1f, std::numeric_limits<float>::infinity()) &&
            mesh->SharesStateWith(*root),
        "Sparse rejection changed an earlier point");
    RequireSurface(
        edit.NoiseGaussian(selection.data(), selection.size(), .2f, .001f), "Sparse motion failed");
    for (auto v : mesh->Vertices()) {
        const auto delta  = ToGLM(mesh->GetPosition(v)) - ToGLM(root->GetPosition(v));
        const bool picked = std::find(selection.begin(), selection.end(), v) != selection.end();
        RequireSurface(
            std::abs(glm::length(delta) - (picked ? .001f : 0.f)) < 2.e-7f,
            "Sparse motion accumulated repeated handles or changed another page");
    }
    CheckTopology(*mesh, 1, 1);
    *mesh = *root;
    RequireSurface(edit.NoiseGaussian(.2f, .001f), "Full coordinate edit failed");
    CheckTopology(*mesh, 1, 1);
    RequireSurface(SurfaceState(*root) == original, "Noise overwrote a retained position page");
    *mesh = *root;

    /*
     * A stale final control and an infinite displacement must leave earlier
     * pages, custom attributes and the context parameter unchanged.
     */
    auto context = std::make_shared<VertexOps::OPExpandAndShrinkContext>(mesh);
    RequireSurface(
        edit.ExpandAndShrink(selection.data(), selection.size(), context),
        "Cross-page selection failed");
    context->SetOffset(.125f);
    const auto first = mesh->MakeSnapshot();
    const auto state = SurfaceState(*first);
    context->SetOffset(.25f);
    const auto second   = mesh->MakeSnapshot();
    const auto accepted = SurfaceState(*second);
    RequireSurface(
        accepted != state && SurfaceState(*first) == state && SurfaceState(*root) == original &&
            context->Offset() == .25f,
        "Drag wrote through a retained branch");
    mesh->SetPosition(Vertex(1488), Point(0, 0, 3));
    const auto external = mesh->MakeSnapshot();
    context->SetOffset(.5f);
    RequireSurface(
        mesh->SharesStateWith(*external) && context->Offset() == .25f,
        "Stale trailing control changed an earlier point");
    *mesh = *second;
    context->SetOffset(std::numeric_limits<float>::infinity());
    RequireSurface(mesh->SharesStateWith(*second), "Invalid drag detached a position page");
    *mesh = *root;
    RequireSurface(SurfaceState(*mesh) == original, "Position undo mismatch");
    *mesh = *second;
    RequireSurface(SurfaceState(*mesh) == accepted, "Position redo mismatch");
    CheckTopology(*mesh, 1, 1);
}

/**
 * @brief Exercises exterior and interior chords with independent contact diagnostics.
 */
void CheckDisks() {
    auto                mesh = std::make_shared<Mesh>();
    std::vector<Vertex> ring;
    for (auto p :
         {Point(0, 0, 0),
          Point(3, 0, 0),
          Point(3, 1, 0),
          Point(1, 1, 0),
          Point(1, 3, 0),
          Point(0, 3, 0)}) {
        ring.push_back(mesh->AddVertex(p));
    }
    mesh->AddFace(ring);
    const auto    saved = mesh->MakeSnapshot();
    VertexOps::OP edit(mesh);
    RequireSurface(
        edit.Connect(ring[2], ring[4]).IsValid() && mesh->IsManifoldTopology() &&
            mesh->FacesCount() == 2 && !Doctor::Inspect(*mesh).IsCleanSurface(),
        "Exterior chord lost its two disk links or escaped diagnosis");
    *mesh = *saved;
    RequireSurface(
        edit.ExtrusionFace(ring[3], nullptr, .25f) && mesh->IsManifoldTopology() &&
            mesh->FacesCount() == 2 && !Doctor::Inspect(*mesh).IsCleanSurface(),
        "Reflex corner did not retain a single fan");
    *mesh               = *saved;
    const auto diagonal = edit.Connect(ring[0], ring[3]);
    RequireSurface(
        diagonal.IsValid() && mesh->FacesCount() == 2 && mesh->EdgesCount() == 7 &&
            edit.Connect(ring[0], ring[3]) == diagonal,
        "An interior diagonal was not shared");
    const auto report = Doctor::Inspect(*mesh);
    RequireSurface(
        report.IsCleanSurface() && report.open_halfedges_.size() == 6, "Boundary changed");
    const auto split = mesh->MakeSnapshot();
    *mesh            = *saved;
    RequireSurface(mesh->FacesCount() == 1 && mesh->SharesStateWith(*saved), "Chord undo failed");
    *mesh = *split;
    RequireSurface(mesh->SharesStateWith(*split), "Chord redo failed");

    auto       tetra  = Shapes::Tetrahedron();
    const auto before = tetra->MakeSnapshot();
    Vertex     result;
    RequireSurface(
        !EdgeOps::OP(tetra).Collapse(Halfedge(0), &result) && !result.IsValid() &&
            tetra->SharesStateWith(*before),
        "A tetrahedron collapsed into coincident disks");
    auto octa = Shapes::Octahedron();
    RequireSurface(
        EdgeOps::OP(octa).Collapse(Halfedge(0), &result) && octa->Available(result) &&
            octa->FacesCount() == 6 && Doctor::Inspect(*octa).IsClean(),
        "Admissible contraction failed");
}

/**
 * @brief Exercises a zero determinant inside a drag, repeated handles and snapshot lifetimes.
 */
void CheckMotion() {
    auto             mesh = Shapes::Hexahedron();
    const auto       root = mesh->MakeSnapshot();
    VertexOps::OP    edit(mesh);
    const std::array faces{Face(0), Face(2)};
    RequireSurface(
        !FaceOps::OP(mesh).Planarization(faces.data(), faces.size()) &&
            mesh->SharesStateWith(*root),
        "Antiparallel faces lost their normal");
    const std::array invalid{Vertex(0), Vertex()};
    RequireSurface(
        !edit.Transform(invalid.data(), invalid.size(), glm::mat4(1)) &&
            !edit.Transform(invalid.data(), 1, glm::mat4(0)) && mesh->SharesStateWith(*root),
        "Invalid transform published positions");
    auto drag = std::make_shared<VertexOps::OPExpandAndShrinkContext>(mesh);
    RequireSurface(edit.ExpandAndShrink(glm::vec3(0), drag, false), "Missing radial directions");
    drag->SetOffset(std::numeric_limits<float>::infinity());
    RequireSurface(drag->Offset() == 0 && mesh->SharesStateWith(*root), "Nonfinite motion");
    drag->SetOffset(-1.f);
    const auto collapsed = Doctor::Inspect(*mesh);
    RequireSurface(
        drag->Offset() == -1.f && mesh->IsManifoldTopology(true) &&
            collapsed.degenerate_edges_.size() == mesh->EdgesCount() &&
            collapsed.degenerate_faces_.size() == mesh->FacesCount(),
        "Radial collapse changed connectivity or escaped diagnosis");
    drag->SetOffset(-2.f);
    RequireSurface(
        drag->Offset() == -2.f && mesh->IsManifoldTopology(true) &&
            Doctor::Inspect(*mesh).reversed_faces_.size() == mesh->FacesCount(),
        "Inversion was blocked or escaped shell diagnosis");
    drag->SetOffset(.5f);
    RequireSurface(
        drag->Offset() == .5f && Doctor::Inspect(*mesh).IsClean(), "Radial expansion failed");
    *mesh = *root;
    drag->SetOffset(.75f);
    RequireSurface(
        mesh->SharesStateWith(*root) && drag->Offset() == .5f, "Stale edit crossed undo");
    const std::array repeated{Vertex(0), Vertex(0)};
    glm::mat4        shift(1);
    shift[3][0]          = -.125f;
    const float original = mesh->GetPosition(Vertex(0))[0];
    RequireSurface(
        edit.Transform(repeated.data(), repeated.size(), shift) &&
            mesh->GetPosition(Vertex(0))[0] == original - .125f,
        "Repeated handle moved twice");
    *mesh = *root;
    const std::array pair{Vertex(0), Vertex(1)};
    RequireSurface(edit.ExpandAndShrink(pair.data(), pair.size(), drag), "Centroid setup failed");
    drag->SetOffset(1);
    RequireSurface(
        drag->Offset() == 1 && mesh->IsManifoldTopology(true) &&
            ToGLM(mesh->GetPosition(pair[0])) == ToGLM(mesh->GetPosition(pair[1])) &&
            !Doctor::Inspect(*mesh).degenerate_edges_.empty(),
        "Collapsed centroid was blocked or undiagnosed");
    drag->SetOffset(.25f);
    RequireSurface(
        drag->Offset() == .25f && Doctor::Inspect(*mesh).IsClean(), "Centroid edit failed");
}

/**
 * @brief Moves a quad through a sheet and diagnoses the contact independently.
 */
void CheckDragIndex() {
    auto       mesh = Shapes::Plane(2, 2);
    const auto a    = mesh->AddVertex(Point(-2, -2, .25f));
    const auto b    = mesh->AddVertex(Point(2, -2, .25f));
    const auto c    = mesh->AddVertex(Point(2, 2, .25f));
    const auto d    = mesh->AddVertex(Point(-2, 2, .25f));
    mesh->AddQuad(a, b, c, d);
    auto          drag = std::make_shared<VertexOps::OPExpandAndShrinkContext>(mesh);
    VertexOps::OP edit(mesh);
    RequireSurface(
        edit.ExpandAndShrink(Vertex(4), glm::vec3(0, 0, -1), drag, false), "Setup failed");
    drag->SetOffset(.125f);
    const auto safe = mesh->MakeSnapshot();
    for (float offset : {.25f, .5f}) {
        drag->SetOffset(offset);
        RequireSurface(
            drag->Offset() == offset && mesh->IsManifoldSurface() &&
                mesh->GetPosition(Vertex(4))[2] == offset &&
                safe->GetPosition(Vertex(4))[2] == .125f &&
                Doctor::CheckSelfIntersections(*mesh) == Doctor::IntersectionStatus::INTERSECTING,
            "Contact blocked a manifold drag or escaped independent detection");
    }
    drag->SetOffset(.0625f);
    RequireSurface(
        mesh->GetPosition(Vertex(4))[2] == .0625f && Doctor::Inspect(*mesh).IsCleanSurface(),
        "Moving away did not clear the contact");
    RequireSurface(
        edit.ExpandAndShrink(a, glm::vec3(-2, -2, -.75f), drag, false), "Reselection failed");
    drag->SetOffset(.125f);
    RequireSurface(
        mesh->GetPosition(a)[2] == .375f && mesh->GetPosition(Vertex(4))[2] == .0625f &&
            Doctor::Inspect(*mesh).IsCleanSurface(),
        "Stale moving set");
}

/**
 * @brief Checks the exact change of Euler counts for a strip and a capped disk at each cube corner.
 */
void CheckCorners() {
    for (unsigned i = 0; i < 8; ++i) {
        auto          mesh = Shapes::Hexahedron();
        const auto    root = mesh->MakeSnapshot();
        VertexOps::OP edit(mesh);
        auto          cap = std::make_shared<VertexOps::OPChamferContext>(mesh);
        RequireSurface(
            edit.Chamfer(Vertex(i), cap, .25f) && mesh->VerticesCount() == 10 &&
                mesh->EdgesCount() == 15 && mesh->FacesCount() == 7 &&
                Doctor::Inspect(*mesh).IsClean(),
            "Cap did not replace a disk");
        cap->SetPercentOffset(.375f);
        RequireSurface(
            cap->PercentOffset() == .375f && Doctor::Inspect(*mesh).IsClean(), "Cap drag");
        *mesh = *root;
        cap->SetPercentOffset(.5f);
        RequireSurface(mesh->SharesStateWith(*root) && cap->PercentOffset() == .375f, "Stale rim");
        auto fan = std::make_shared<VertexOps::OPExtrusionFaceContext>(mesh);
        RequireSurface(
            edit.ExtrusionFace(Vertex(i), fan, .25f) && mesh->VerticesCount() == 11 &&
                mesh->EdgesCount() == 18 && mesh->FacesCount() == 9 &&
                Doctor::Inspect(*mesh).IsClean(),
            "Extruded fan did not retain the apex");
        fan->SetPercentOffset(.125f);
        RequireSurface(
            fan->PercentOffset() == .125f && Doctor::Inspect(*mesh).IsClean(), "Fan drag");
    }
}

/**
 * @brief Requires independent solids for an exact set whose combined boundary pinches.
 */
void CheckPartsAndAliases() {
    auto                    a = Box(glm::vec3(0), glm::vec3(1));
    std::vector<CsgPolygon> parts;
    for (const auto offset : {glm::vec3(1, 1, 0), glm::vec3(1), glm::vec3(.5f)}) {
        auto       b  = Box(offset, offset + glm::vec3(1));
        const auto op = offset.x == 1 ? Boolean::UNION : Boolean::XOR;
        Measure    before, after;
        a->LoopAsMeshSoup(&before);
        RequireSurface(
            !Compute(a.get(), b.get(), a.get(), op), "Singular single shell was published");
        a->LoopAsMeshSoup(&after);
        RequireSurface(
            before.points_ == after.points_ && before.edges_ == after.edges_ &&
                before.volume_ == after.volume_,
            "Failure replaced an aliased operand");
        RequireSurface(
            ComputeParts(*a, *b, parts, op) && parts.size() == 2 && CheckParts(parts),
            "Separated material sectors were lost");
        Measure sum;
        sum.Accumulate(parts);
        RequireSurface(
            std::abs(sum.volume_ - (offset.x == 1 ? 2. : 1.75)) < 1e-10, "Contact volume mismatch");
    }
    auto face = Box({1, 0, 0}, {2, 1, 1});
    RequireSurface(
        ComputeParts(*a, *face, parts, Boolean::UNION) && parts.size() == 1 && CheckParts(parts),
        "A full face contact must remove the interior wall");
    CsgPolygon empty;
    RequireSurface(
        !ComputeParts(*a, empty, parts, Boolean::UNION) && parts.size() == 1 && CheckParts(parts),
        "Invalid input lost the last result");
    RequireSurface(
        ComputeParts(*a, *a, parts, Boolean::A_NOT_B) && parts.empty(), "Nonempty self difference");
}

/**
 * @brief Nests two cavities and an island and measures the surviving material analytically.
 * @param seed Translation and exact power-of-two scale for this assembly.
 */
void CheckIsland(unsigned seed) {
    const float     scale = std::ldexp(1.f, int(seed % 7) - 3);
    const glm::vec3 p(int(seed % 83) - 41, int((seed / 83) % 97) - 48, int(seed % 31) - 15);
    const auto      box = [&](float margin) {
        return Box(p + glm::vec3(margin * scale), p + glm::vec3((10 - margin) * scale));
    };
    auto target = box(0);
    for (int i = 1; i <= 3; ++i) {
        auto other = box(static_cast<float>(i));
        RequireSurface(
            Compute(
                target.get(),
                other.get(),
                target.get(),
                i == 2 ? Boolean::UNION : Boolean::A_NOT_B),
            "Nested island was rejected");
    }
    Measure volume;
    target->LoopAsMeshSoup(&volume);
    RequireSurface(
        CheckSurface(*target, volume) && !volume.BrokenFans() && !volume.Unpaired() &&
            volume.faces_ == 24 && std::abs(volume.volume_ - 640. * scale * scale * scale) < 1e-8,
        "Island volume or winding");
}
}

/**
 * @brief Runs deterministic edits and an optional extended nested-solid campaign.
 * @param argc Argument count.
 * @param argv Optional number of island fixtures.
 * @return Zero after all structural and geometric checks pass.
 */
int main(int argc, char** argv) {
    const auto count = argc > 1 ? std::stoul(argv[1]) : 256;
    CheckDisks();
    CheckMotion();
    CheckMotionPages();
    CheckDragIndex();
    CheckCorners();
    CheckPartsAndAliases();
    for (unsigned i = 0; i < count; ++i) {
        CheckIsland(i);
    }
    std::printf("Constructive edits and %lu nested solids passed\n", count);
}
