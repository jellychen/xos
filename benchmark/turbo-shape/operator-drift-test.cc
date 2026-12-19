/**
 * @file operator-drift-test.cc
 * @brief Checks rail geometry, branched selections, retained previews and COW undo.
 */

#include "surface-state.h"
#include "surface-topology.h"

#include <surface/doctor/doctor.h>
#include <surface/operator/edge/op.h>
#include <surface/operator/edge/op-drift-context.h>
#include <surface/operator/edge/op-ringcut-context.h>

#include <array>
#include <limits>

namespace {
using namespace XOS::TS::Surface;
using namespace XOS::TS::Surface::EdgeOps;
using namespace XOS::TS::Test;

/**
 * @brief Checks both rail directions on a regular sheet, including duplicate edges.
 */
void CheckChain() {
    auto mesh = MakeSample(SampleKind::SHEET, 8, 8, false, 0);
    LabelSurface(*mesh, 5);
    const auto source  = mesh->MakeSnapshot();
    const auto initial = SurfaceState(*source);
    OP         edit(mesh);
    auto       state = std::make_shared<OPDriftContext>(mesh);
    const auto side  = [&](unsigned a, unsigned b) {
        return mesh->FindHalfedge(Vertex(a), Vertex(b));
    };
    const std::array chain{side(39, 40), side(38, 39), side(41, 40), side(41, 42), side(40, 39)};
    RequireSurface(edit.Drift(chain.data(), chain.size(), state, .25f), "Chain slide failed");
    auto       previous = mesh->MakeSnapshot();
    const auto accepted = SurfaceState(*previous);
    for (auto value : {2.0f, -2.0f, std::numeric_limits<float>::quiet_NaN()}) {
        state->SetPercentOffset(value);
        RequireSurface(
            state->PercentOffset() == .25f && SurfaceState(*mesh) == accepted,
            "Invalid preview published");
        RequireSurface(
            !edit.Drift(chain.data(), chain.size(), state, value) &&
                state->PercentOffset() == .25f && SurfaceState(*mesh) == accepted,
            "Invalid slide replaced the accepted state");
    }

    for (float value : {1.f, -1.f}) {
        state->SetPercentOffset(value);
        RequireSurface(
            state->PercentOffset() == value && mesh->IsManifoldTopology() &&
                Doctor::Inspect(*mesh).degenerate_edges_.size() == 5,
            "Rail endpoints must reach their neighbors without welding");
    }
    for (float value : {-.5f, .5f, -.25f, .25f}) {
        state->SetPercentOffset(value);
        CheckTopology(*mesh, 1, 1);
        RequireSurface(Doctor::Inspect(*mesh).IsCleanSurface(), "Damaged rail geometry");
        for (auto v : mesh->Vertices()) {
            const auto delta = mesh->GetPosition(v) - source->GetPosition(v);
            if (v.Index() >= 38 && v.Index() <= 42) {
                RequireSurface(
                    delta[0] == 0 && delta[2] == 0 && std::abs(delta[1]) == std::abs(value) / 8,
                    "Incorrect rail distance");
                const auto positive = previous->GetPosition(v)[1] - source->GetPosition(v)[1];
                RequireSurface(delta[1] == 4 * positive * value, "Wrong rail direction");
            } else {
                RequireSurface(Sqrnorm(delta) == 0, "Unselected vertex moved");
            }
        }
    }
    RequireSurface(SurfaceState(*mesh) == accepted, "Repeated preview drifted");
    state->SetPercentOffset(0);
    RequireSurface(SurfaceState(*mesh) == initial, "Zero did not restore the source");
    state->SetPercentOffset(.25f);
    RequireSurface(SurfaceState(*mesh) == accepted, "Preview redo mismatch");

    const std::array branch{side(39, 40), side(40, 41), side(40, 49)};
    RequireSurface(
        !edit.Drift(branch.data(), branch.size(), state, .2f) &&
            !edit.Drift(nullptr, 1, state, .2f) && !edit.Drift(Halfedge(), state, .2f) &&
            !edit.Drift(side(0, 1), state, .2f) && !edit.Drift(chain.front(), nullptr, 0) &&
            SurfaceState(*mesh) == accepted,
        "Invalid rail selection changed geometry");
    *mesh = *source;
    state->SetPercentOffset(-.5f);
    RequireSurface(
        SurfaceState(*mesh) == initial && SurfaceState(*previous) == accepted,
        "Stale preview modified another version");
}

/**
 * @brief Splits both orientations of each edge, checking the old and new boundary representatives.
 */
void CheckSplitSides() {
    auto parent = MakeSample(SampleKind::SHEET, 5, 4, false, 73);
    LabelSurface(*parent, 8);
    const auto saved = SurfaceState(*parent);
    for (auto side : parent->Halfedges()) {
        auto       mesh     = parent->MakeSnapshot();
        const auto twin     = parent->OppositeHalfedge(side);
        const auto end      = parent->ToVertex(side);
        const auto from     = parent->FromVertex(side);
        const auto point    = Mix(parent->GetPosition(from), parent->GetPosition(end), .25f);
        const auto inserted = mesh->InsertVertex(side, point);
        const auto vertex   = mesh->ToVertex(inserted);
        const auto left     = mesh->OppositeHalfedge(inserted);
        const auto expected = parent->IsBoundary(end) && !parent->IsBoundary(twin)
                                  ? parent->GetHalfedge(end)
                                  : inserted;
        RequireSurface(
            mesh->GetHalfedge(end) == expected &&
                mesh->GetHalfedge(vertex) == (parent->IsBoundary(twin) ? twin : left) &&
                mesh->FromVertex(inserted) == end && mesh->ToVertex(side) == vertex &&
                mesh->FromVertex(side) == from && mesh->NextHalfedge(side) == left &&
                mesh->NextHalfedge(inserted) == twin,
            "Split moved a boundary representative or lost an endpoint");
        CheckTopology(*mesh, 1, 1);
        const auto completed = SurfaceState(*mesh);
        const auto redo      = mesh->MakeSnapshot();
        *mesh                = *parent;
        RequireSurface(SurfaceState(*mesh) == saved, "Split undo changed the parent");
        *mesh = *redo;
        RequireSurface(SurfaceState(*mesh) == completed, "Split redo changed the output");
    }

    /*
     * Adjacent corners cannot form a chord. Fail before growing either domain.
     */
    auto       mesh     = parent->MakeSnapshot();
    const auto start    = mesh->GetHalfedge(Face(0));
    bool       rejected = false;
    try {
        mesh->InsertEdge(start, mesh->NextHalfedge(start));
    } catch (const std::runtime_error&) {
        rejected = true;
    }
    RequireSurface(
        rejected && mesh->SharesStateWith(*parent) && SurfaceState(*parent) == saved,
        "Invalid chord mutated the mesh");
}

/**
 * @brief Verifies that a ring moves coherently and updates both geometric and UV coordinates.
 */
void CheckRing() {
    auto mesh = MakeSample(SampleKind::SHEET, 8, 4, false, 0);
    LabelSurface(*mesh, 73);
    auto uv     = mesh->AddVertexProperty<glm::vec2>("v:topo:uv");
    auto corner = mesh->AddHalfedgeProperty<glm::vec2>("h:topo:uv");
    for (auto v : mesh->Vertices()) {
        const auto& p = mesh->GetPosition(v);
        uv.Set(v, {p[0], p[1]});
    }
    for (auto face : mesh->Faces()) {
        for (auto h : mesh->Halfedges(face)) {
            corner.Set(h, uv[mesh->ToVertex(h)] + glm::vec2(0, face.Index() / 8));
        }
    }
    auto       parent  = mesh->MakeSnapshot();
    const auto initial = SurfaceState(*parent);
    const auto edge    = mesh->GetEdge(mesh->FindHalfedge(Vertex(21), Vertex(22)));
    auto       state   = std::make_shared<OPRingcutContext>(mesh);
    auto       wrong   = std::make_shared<OPRingcutContext>(parent);
    OP         edit(mesh);
    RequireSurface(
        !edit.RingCut(Edge(), state).IsValid() && !edit.RingCut(edge, wrong).IsValid() &&
            SurfaceState(*mesh) == initial,
        "Foreign ring accepted");
    RequireSurface(
        edit.RingCut(edge, state).IsValid() && state->PercentOffset() == .5f,
        "Ring not initialized at the midpoint");
    const auto  middle   = SurfaceState(*mesh);
    const auto  retained = mesh->MakeSnapshot();
    const auto* shared   = &retained->GetPosition(Vertex(45));
    const auto* links =
        &retained->GetHalfedgeProperty<XOS::TS::Surface::Detail::HalfedgeConnectivity>(
            "h:connectivity")[Halfedge(0)];
    const Point* detached = nullptr;
    RequireSurface(mesh->VerticesCount() == 50 && mesh->FacesCount() == 36, "Wrong strip length");
    for (auto t : {.25f, .75f, .125f, .5f}) {
        state->SetPercentOffset(t);
        const auto* point = &mesh->GetPosition(Vertex(45));
        if (!detached) {
            detached = point;
        }
        RequireSurface(
            point != shared && point == detached &&
                &mesh->GetHalfedgeProperty<XOS::TS::Surface::Detail::HalfedgeConnectivity>(
                    "h:connectivity")[Halfedge(0)] == links &&
                SurfaceState(*retained) == middle,
            "Drag rebuilt connectivity, copied a private page or changed the saved frame");
        const auto vuv = mesh->GetVertexProperty<glm::vec2>("v:topo:uv");
        const auto huv = mesh->GetHalfedgeProperty<glm::vec2>("h:topo:uv");
        const auto x   = mesh->GetPosition(Vertex(45))[0];
        RequireSurface(
            state->PercentOffset() == t && std::abs(x - 3.5f / 8) == std::abs(t - .5f) / 8,
            "Ring did not reach the requested fraction");
        for (auto face : mesh->Faces()) {
            for (auto h : mesh->Halfedges(face)) {
                const auto  v = mesh->ToVertex(h);
                const auto& p = mesh->GetPosition(v);
                RequireSurface(v.Index() < 45 || p[0] == x, "Ring reversed between faces");
                RequireSurface(
                    vuv[v] == glm::vec2(p[0], p[1]) && huv[h][0] == p[0],
                    "Ring lost interpolated UVs");
                const auto row =
                    (mesh->GetFaceProperty<uint32_t>("f:sample")[face] - (73 + 1) * 65537u) / 8;
                RequireSurface(huv[h][1] == p[1] + row, "Ring joined unrelated UV islands");
            }
        }
        CheckTopology(*mesh, 1, 1);
        RequireSurface(Doctor::Inspect(*mesh).IsCleanSurface(), "Invalid ring result");
    }
    for (float invalid : {0.f, 1.f, -.1f, std::numeric_limits<float>::infinity()}) {
        state->SetPercentOffset(invalid);
    }
    RequireSurface(
        SurfaceState(*mesh) == middle && state->PercentOffset() == .5f,
        "Ring committed an endpoint");
    *mesh = *parent;
    state->SetPercentOffset(.3f);
    RequireSurface(SurfaceState(*mesh) == initial, "Ring preview overwrote undo");

    auto       triangles = MakeSample(SampleKind::SHEET, 4, 4, true, 0);
    const auto saved     = triangles->MakeSnapshot();
    RequireSurface(
        !OP(triangles).RingCut(Edge(0), nullptr).IsValid() && triangles->SharesStateWith(*saved),
        "Triangle ring changed");
    auto thin = MakeSample(SampleKind::SHEET, 4, 4, false, 0);
    for (unsigned i = 0; i < 5; ++i) {
        thin->SetPosition(Vertex(5 * i + 1), Point(std::nextafter(.5f, 0.f), i * .25f, 0));
    }
    auto untouched = thin->MakeSnapshot();
    auto rail      = thin->GetEdge(thin->FindHalfedge(Vertex(1), Vertex(2)));
    RequireSurface(
        OP(thin).RingCut(rail, nullptr).IsValid() && thin->IsManifoldTopology() &&
            thin->FacesCount() == 20 && untouched->FacesCount() == 16 &&
            !Doctor::Inspect(*thin).degenerate_edges_.empty(),
        "Rounded midpoint damaged the ring or escaped the diagnostic");
}

/**
 * @brief Checks disjoint closed rails, a right-angle corner and the single-edge overload.
 */
void CheckLoops() {
    auto mesh = MakeSample(SampleKind::TORUS, 16, 12, false, 0);
    LabelSurface(*mesh, 7);
    auto                  before = mesh->MakeSnapshot();
    std::vector<Halfedge> loops;
    for (unsigned start : {16, 96}) {
        for (unsigned i = 0; i < 16; ++i) {
            loops.push_back(mesh->FindHalfedge(Vertex(start + i), Vertex(start + (i + 1) % 16)));
        }
    }
    RequireSurface(
        OP(mesh).Drift(loops.data(), loops.size(), nullptr, .1f), "Closed rails rejected");
    CheckTopology(*mesh, 0, 0);
    RequireSurface(Doctor::Inspect(*mesh).IsClean(), "Damaged closed rails");
    const auto after = SurfaceState(*mesh);
    RequireSurface(after != SurfaceState(*before), "Closed rails did not move");
    *mesh = *before;
    RequireSurface(OP(mesh).Drift(loops.front(), nullptr, -.1f), "Single rail rejected");
    RequireSurface(Doctor::Inspect(*mesh).IsClean(), "Single rail broke the surface");
    *mesh = *before;
    const std::array corner{loops.front(), mesh->FindHalfedge(Vertex(17), Vertex(33))};
    RequireSurface(
        OP(mesh).Drift(corner.data(), corner.size(), nullptr, .05f) &&
            Doctor::Inspect(*mesh).IsClean(),
        "Corner slide failed");
}
}

/**
 * @brief Tests the individual and range overloads of edge drift.
 * @return Zero when geometry and history agree.
 */
int main() {
    CheckChain();
    CheckLoops();
    CheckSplitSides();
    CheckRing();
    return 0;
}
