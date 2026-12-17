/**
 * @file surface-deformation-test.cc
 * @brief Exercises absolute drags, stale contexts, singular maps and retained COW versions.
 */

#include "surface-state.h"
#include "surface-topology.h"

#include <surface/operator/deformation/op.h>
#include <surface/operator/deformation/op-contort-context.h>
#include <surface/operator/deformation/op-cubization-context.h>
#include <surface/operator/deformation/op-laplace-smoothing-context.h>
#include <surface/operator/deformation/op-sphericize-context.h>
#include <surface/operator/deformation/op-taper-context.h>
#include <surface/operator/deformation/op-vertex-normal-offset-context.h>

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
    RequireSurface(
        edit.MirrorX() && edit.MirrorX() && edit.MirrorY() && edit.MirrorY() && edit.MirrorZ() &&
            edit.MirrorZ() && SurfaceState(*mesh) == original && SurfaceState(*input) == original,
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
    RequireSurface(!mesh->SharesGeometryWith(*saved), "Valid drag had no effect");
    RequireSurface(apply(edit, context), "Reusing a drag context failed");
    *mesh = *root;
    update(context, 0.09f);
    RequireSurface(
        mesh->SharesStateWith(*root) && SurfaceState(*mesh) == SurfaceState(*root),
        "Stale drag overwrote undo");
}

/**
 * @brief Rejects projective crossings and endpoint collapses without replacing a live version.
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
        !edit.Transform(glm::mat4(0)) && !edit.Transform(crossing) && !edit.Transform(large) &&
            mesh->SharesStateWith(*original),
        "A singular map or collapsed point was published");
    const auto taper = std::make_shared<OPTaperContext>(mesh);
    RequireSurface(
        !edit.Taper(taper, CoordinateDir::PZ, 1) && mesh->SharesStateWith(*original),
        "Collapsed cap escaped validation");
    RequireSurface(edit.Taper(taper, CoordinateDir::PZ, 0.15f), "Taper recovery rejected");
    const auto last = mesh->MakeSnapshot();
    taper->SetPercentOffset(1);
    RequireSurface(
        mesh->SharesStateWith(*last) && taper->PercentOffset() == 0.15f,
        "Invalid drag discarded the last accepted parameter");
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
