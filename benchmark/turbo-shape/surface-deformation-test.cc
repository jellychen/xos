/**
 * @file surface-deformation-test.cc
 * @brief Exercises absolute drags, stale contexts, singular maps and retained COW versions.
 */

#include "doctor-fixtures.h"
#include "surface-state.h"
#include "surface-topology.h"

#include <surface/doctor/doctor.h>
#include <surface/operator/deformation/op.h>
#include <surface/operator/deformation/op-contort-context.h>
#include <surface/operator/deformation/op-cubization-context.h>
#include <surface/operator/deformation/op-laplace-smoothing-context.h>
#include <surface/operator/deformation/op-sphericize-context.h>
#include <surface/operator/deformation/op-taper-context.h>
#include <surface/operator/deformation/op-vertex-normal-offset-context.h>

#include <surface/operator/edge/op.h>
#include <surface/operator/vertex/op.h>

#include <array>
#include <limits>

namespace {

using namespace XOS::TS::Surface;
using namespace XOS::TS::Surface::DeformationOps;
using namespace XOS::TS::Test;
using XOS::TS::Math3D::CoordinateDir;

/**
 * @brief Compares sampled drags with one direct application of the final parameter.
 * @param axis Signed coordinate direction.
 * @param deleted Include holes in the physical slot range.
 */
void CheckDrag(CoordinateDir axis, bool deleted) {
    auto mesh = MakeSample(SampleKind::TORUS, 55, 35, false, 421, true);
    if (deleted) {
        mesh->DeleteVertex(Vertex(731));
    }
    LabelSurface(*mesh, 42);
    const auto input    = mesh->MakeSnapshot();
    const auto original = SurfaceState(*mesh);
    auto       direct   = input->MakeSnapshot();

    /*
     * Angles are absolute. A stale context must never overwrite a restored branch.
     */
    OP   edit(mesh);
    auto twist = std::make_shared<OPContortContext>(mesh);
    RequireSurface(edit.Contort(twist, axis, 10), "Initial twist rejected");
    twist->RotateTo(-7);
    twist->RotateTo(20);
    RequireSurface(
        OP(direct).Contort(nullptr, axis, 20) && SurfaceState(*mesh) == SurfaceState(*direct),
        "Absolute twist accumulated intermediate angles");
    CheckTopology(*mesh);
    twist->RotateTo(0);
    RequireSurface(SurfaceState(*mesh) == original, "Zero twist failed to restore positions");
    twist->RotateTo(20);
    *mesh = *input;
    twist->RotateTo(11);
    RequireSurface(
        mesh->SharesStateWith(*input) && twist->GetRotateAngle() == 20,
        "A stale twist overwrote undo");

    /*
     * The second setup reuses the context but must replace all earlier slot values.
     */
    auto taper = std::make_shared<OPTaperContext>(mesh);
    *direct    = *input;
    RequireSurface(edit.Taper(taper, axis, 0.15f), "Initial taper rejected");
    taper->SetPercentOffset(0.27f);
    RequireSurface(
        OP(direct).Taper(nullptr, axis, 0.27f) && SurfaceState(*mesh) == SurfaceState(*direct),
        "Interpolated taper diverged from direct evaluation");
    const auto saved = mesh->MakeSnapshot();
    taper->SetPercentOffset(std::numeric_limits<float>::quiet_NaN());
    RequireSurface(mesh->SharesStateWith(*saved), "Invalid taper changed its input");
    RequireSurface(
        edit.Taper(taper, CoordinateDir::NZ, 0.1f) &&
            OP(direct).Taper(nullptr, CoordinateDir::NZ, 0.2f),
        "Repeated taper rejected");
    taper->SetPercentOffset(0.2f);
    RequireSurface(
        SurfaceState(*mesh) == SurfaceState(*direct), "Reused context kept an old field");
    *mesh = *input;
    taper->SetPercentOffset(0.5f);
    RequireSurface(
        mesh->SharesStateWith(*input) && SurfaceState(*mesh) == original,
        "An obsolete taper modified a restored branch");

    /*
     * Two reflections must recover even signed zeros and deleted-slot coordinates.
     */
    RequireSurface(edit.MirrorX(), "Initial reflection failed");
    CheckTopology(*mesh);
    const auto labels = input->GetHalfedgeProperty<uint32_t>("h:sample");
    const auto result = mesh->GetHalfedgeProperty<uint32_t>("h:sample");
    for (auto h : input->Halfedges()) {
        const auto v = input->FromVertex(h);
        const auto p = ToGLM(input->GetPosition(v));
        RequireSurface(
            mesh->ToVertex(h) == v && mesh->NextHalfedge(h) == input->PrevHalfedge(h) &&
                mesh->PrevHalfedge(h) == input->NextHalfedge(h) &&
                result[h] == labels[input->PrevHalfedge(h)] &&
                ToGLM(mesh->GetPosition(v)) == glm::vec3(-p.x, p.y, p.z),
            "Reflection changed a corner, label or endpoint");
    }
    RequireSurface(
        edit.MirrorX() && edit.MirrorY() && edit.MirrorY() && edit.MirrorZ() && edit.MirrorZ() &&
            SurfaceState(*mesh) == original && SurfaceState(*input) == original,
        "Mirror involution or COW isolation failed");
}

/**
 * @brief Reuses one context, tests rejected values and tries to edit after restoring the parent.
 * @param apply Starts the operation with an absolute parameter.
 * @param update Applies the next absolute value through the captured drag context.
 */
template <class Context, class Apply, class Update>
void CheckContext(const Apply& apply, const Update& update) {
    auto mesh = MakeSample(SampleKind::TORUS, 22, 16, true, 42);
    LabelSurface(*mesh, 501);
    auto root    = mesh->MakeSnapshot();
    auto context = std::make_shared<Context>(mesh);
    OP   edit(mesh);
    RequireSurface(apply(edit, context), "Drag initialization rejected");
    const auto saved = mesh->MakeSnapshot();
    update(context, std::numeric_limits<float>::infinity());
    RequireSurface(mesh->SharesStateWith(*saved), "Nonfinite drag escaped");
    update(context, 0.07f);
    if constexpr (requires { context->Offset(); }) {
        RequireSurface(context->Offset() == .07f, "Displacement not retained");
    } else {
        RequireSurface(context->PercentOffset() == .07f, "Weight not retained");
    }
    RequireSurface(!mesh->SharesGeometryWith(*saved), "Valid drag had no effect");
    RequireSurface(apply(edit, context), "Reusing a drag context failed");
    *mesh = *root;
    update(context, 0.09f);
    RequireSurface(
        mesh->SharesStateWith(*root) && SurfaceState(*mesh) == SurfaceState(*root),
        "Stale drag overwrote undo");
}

/**
 * @brief Checks absolute interpolation across pages, a sparse gap and retained parents.
 */
void CheckPages() {
    for (bool sparse : {false, true}) {
        auto mesh = MakeSample(SampleKind::TORUS, 47, 43, false, 502);
        if (sparse) {
            mesh->DeleteVertex(Vertex(513));
        }
        LabelSurface(*mesh, 42);
        auto       root    = mesh->MakeSnapshot();
        const auto input   = SurfaceState(*root);
        auto       session = std::make_shared<OPLaplaceSmoothingContext>(mesh);
        RequireSurface(
            OP(mesh).LaplaceSmoothing(0, session) && mesh->SharesStateWith(*root),
            "Zero Laplace setup detached position pages");
        session->SetPercentOffset(.125f);
        auto       first    = mesh->MakeSnapshot();
        const auto expected = SurfaceState(*first);
        session->SetPercentOffset(.25f);
        session->SetPercentOffset(.125f);
        RequireSurface(
            SurfaceState(*root) == input && SurfaceState(*first) == expected &&
                SurfaceState(*mesh) == expected && input != expected,
            "Multi-page interpolation changed a parent or accumulated error");

        /*
         * Repeated handles must read the same original position. A bad final
         * handle must leave even the first page shared with the caller.
         */
        const auto       kept = mesh->MakeSnapshot();
        const std::array pair{Vertex(15), Vertex(1600)};
        const std::array repeated{pair[0], pair[1], pair[0]};
        const std::array invalid{pair[0], pair[1], Vertex{}};
        glm::mat4        translation(1);
        translation[3].x = .125f;
        auto direct      = mesh->MakeSnapshot();
        RequireSurface(
            !VertexOps::OP(mesh).Transform(invalid.data(), invalid.size(), translation) &&
                mesh->SharesStateWith(*kept) &&
                VertexOps::OP(mesh).Transform(repeated.data(), repeated.size(), translation) &&
                VertexOps::OP(direct).Transform(pair.data(), pair.size(), translation) &&
                SurfaceState(*direct) == SurfaceState(*mesh) && SurfaceState(*kept) == expected,
            "Repeated or invalid vertices broke a multi-page edit");
        CheckTopology(*mesh);
    }
}

/**
 * @brief Compares direct boundary caps to polygon assembly and checks a rejected dissolve.
 */
void CheckCaps() {
    for (bool triangles : {false, true}) {
        auto mesh = MakeSample(SampleKind::TORUS, 35, 22, triangles, 779);
        LabelSurface(*mesh, 231);
        const auto h = mesh->GetHalfedge(Face(0));
        mesh->DeleteFace(Face(0));
        const auto          open      = mesh->MakeSnapshot();
        const auto          input     = SurfaceState(*open);
        auto                reference = mesh->MakeSnapshot();
        std::vector<Vertex> ring;
        auto                next = h;
        do {
            ring.push_back(mesh->ToVertex(next));
            next = mesh->NextHalfedge(next);
        } while (next != h);
        RequireSurface(
            reference->AddFace(ring).IsValid() && OP(mesh).FillHole(h) && !OP(mesh).FillHole(h) &&
                !OP(mesh).FillHole(Halfedge{}) && SurfaceState(*mesh) == SurfaceState(*reference) &&
                SurfaceState(*open) == input,
            "Cap changed an existing handle, label or boundary order");
        CheckTopology(*mesh, 0, 0);
    }
    auto box = std::make_shared<Mesh>();
    Solids::Box(*box);
    const auto plain = box->MakeSnapshot();
    RequireSurface(
        !EdgeOps::OP(box).DissolveCoplanar() && box->SharesStateWith(*plain) &&
            !box->HasFaceProperty("f:normal"),
        "Rejected dissolve added a cache");
    auto       normals = box->AddFaceProperty<Normal>("f:normal", Normal(1, 2, 3));
    const auto cached  = box->MakeSnapshot();
    RequireSurface(
        !EdgeOps::OP(box).DissolveCoplanar() && box->SharesStateWith(*cached) &&
            normals[Face(0)] == Normal(1, 2, 3),
        "Rejected dissolve overwrote normals");
}

/**
 * @brief Exercises parallel ring reversal with a deleted vertex and two corner columns.
 */
void CheckLargeReflection() {
    auto mesh = MakeSample(SampleKind::TORUS, 128, 144, false, 422);
    mesh->DeleteVertex(Vertex(8193));
    LabelSurface(*mesh, 18);
    auto uv = mesh->AddHalfedgeProperty<glm::vec2>("h:topo:uv");
    for (auto h : mesh->Halfedges()) {
        uv.Set(h, glm::vec2(float(h.Index()), float(mesh->ToVertex(h).Index())));
    }
    const auto parent   = mesh->MakeSnapshot();
    const auto input    = SurfaceState(*parent);
    const auto original = parent->GetHalfedgeProperty<glm::vec2>("h:topo:uv");
    OP         edit(mesh);
    RequireSurface(edit.MirrorZ(), "Large reflection failed");
    CheckTopology(*mesh, 1, -1);
    const auto reflected = mesh->GetHalfedgeProperty<glm::vec2>("h:topo:uv");
    for (auto h : parent->Halfedges()) {
        RequireSurface(
            reflected[h] == original[parent->PrevHalfedge(h)] &&
                mesh->ToVertex(h) == parent->FromVertex(h) &&
                mesh->NextHalfedge(h) == parent->PrevHalfedge(h),
            "Reflected UV or link crossed a page boundary");
    }
    RequireSurface(
        edit.MirrorZ() && SurfaceState(*mesh) == input && SurfaceState(*parent) == input,
        "Double reflection changed the original state");
    const auto restored = mesh->GetHalfedgeProperty<glm::vec2>("h:topo:uv");
    for (auto h : parent->Halfedges()) {
        RequireSurface(restored[h] == original[h], "Reflection did not restore the UV seam");
    }
}

/**
 * @brief Compares the axial box projection to six independent ray-plane intersections.
 */
void CheckProjection() {
    using XOS::TS::Math3D::Ray;
    using XOS::TS::Math3D::AABB::Box;
    const auto root = MakeSample(SampleKind::TORUS, 37, 29, false, 29);
    root->DeleteVertex(Vertex(513));
    for (const auto& box :
         {Box(glm::vec3(-2), glm::vec3(2)), Box({-.45f, -2.7f, -.9f}, {3.5f, 1.4f, 5.3f})}) {
        const auto center  = box.GetCenter();
        auto       mesh    = root->MakeSnapshot();
        auto       context = std::make_shared<OPCubizationContext>(mesh);
        RequireSurface(OP(mesh).Cubization(.25f, box, context), "Box projection failed");
        const auto first = mesh->MakeSnapshot();
        context->SetPercentOffset(.625f);
        RequireSurface(context->PercentOffset() == .625f, "Box drag lost the sparse selection");
        for (auto vertex : root->Vertices()) {
            const auto p = ToGLM(root->GetPosition(vertex));
            const Ray  ray(center, p - center);
            float      distance = std::numeric_limits<float>::max();
            auto       target   = p;
            for (unsigned side = 0; side < 6; ++side) {
                glm::vec3 hit;
                if (ray.Intersect(box.GetPlane(side), &hit) &&
                    glm::distance(center, hit) < distance) {
                    target   = hit;
                    distance = glm::distance(center, hit);
                }
            }
            RequireSurface(
                ToGLM(first->GetPosition(vertex)) == p * .75f + target * .25f &&
                    ToGLM(mesh->GetPosition(vertex)) == p * .375f + target * .625f,
                "Box projection differs from the six-plane reference");
        }
    }
}

/**
 * @brief Separates undefined projective transforms from finite but collapsed results.
 */
void CheckRejection() {
    auto mesh = MakeSample(SampleKind::PRISM, 16, 10, false, 15);
    LabelSurface(*mesh, 15);
    auto      original = mesh->MakeSnapshot();
    OP        edit(mesh);
    glm::mat4 crossing(1);
    crossing[0][3] = 2;
    glm::mat4 large(1);
    large[3][0] = 1e25f;
    large[3][1] = 1e25f;
    RequireSurface(
        !edit.Transform(glm::mat4(0)) && !edit.Transform(crossing) &&
            mesh->SharesStateWith(*original),
        "A singular map or a projective pole was evaluated");
    RequireSurface(
        edit.Transform(large) && mesh->IsManifoldTopology(true) &&
            !Doctor::Inspect(*mesh).degenerate_edges_.empty(),
        "Finite rounded coordinates lost incidence or escaped diagnosis");
    *mesh            = *original;
    const auto taper = std::make_shared<OPTaperContext>(mesh);
    RequireSurface(
        edit.Taper(taper, CoordinateDir::PZ, 1) && mesh->IsManifoldTopology(true) &&
            !Doctor::Inspect(*mesh).degenerate_faces_.empty(),
        "Full taper failed to preserve the cap connectivity");
    taper->SetPercentOffset(.15f);
    RequireSurface(Doctor::Inspect(*mesh).IsClean(), "Taper failed to recover the cap");
    taper->SetPercentOffset(1);
    RequireSurface(
        taper->PercentOffset() == 1 && mesh->IsManifoldTopology(true) &&
            !Doctor::Inspect(*mesh).degenerate_faces_.empty(),
        "The interactive taper did not match the direct edit");
    const auto last    = mesh->MakeSnapshot();
    const auto foreign = std::make_shared<OPContortContext>(original);
    RequireSurface(
        !edit.Contort(foreign, CoordinateDir::PZ, 25) && mesh->SharesStateWith(*last),
        "Foreign context attached to a different mesh");
}

}

/**
 * @brief Verifies twelve signed-axis configurations plus rejection and recovery paths.
 * @return Zero if the edits preserve topology and version isolation.
 */
int main() {
    for (int axis = 0; axis < 6; ++axis) {
        CheckDrag(static_cast<CoordinateDir>(axis), false);
        CheckDrag(static_cast<CoordinateDir>(axis), true);
    }
    CheckPages();
    CheckCaps();
    CheckLargeReflection();
    CheckProjection();
    CheckRejection();
    const auto fraction = [](auto& context, float value) { context->SetPercentOffset(value); };
    CheckContext<OPCubizationContext>(
        [](OP& edit, auto& context) { return edit.Cubization(0.02f, context); }, fraction);
    CheckContext<OPSphericizeContext>(
        [](OP& edit, auto& context) { return edit.Sphericize(0.02f, context); }, fraction);
    CheckContext<OPLaplaceSmoothingContext>(
        [](OP& edit, auto& context) { return edit.LaplaceSmoothing(0.02f, context); }, fraction);
    CheckContext<OPVertexNormalOffsetContext>(
        [](OP& edit, auto& context) { return edit.VertexNormalOffset(0.02f, context); },
        [](auto& context, float value) { context->SetOffset(value); });
}
