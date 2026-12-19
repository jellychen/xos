/**
 * @file shrink-wrap-test.cc
 * @brief Verifies constrained projection, Blender coordinates and transactional rollback.
 */

#include "surface-state.h"
#include "surface-topology.h"

#include <surface/doctor/doctor.h>
#include <surface/operator/deformation/op.h>

#include <array>
#include <cmath>
#include <cstdio>
#include <limits>
#include <string_view>

namespace {

using namespace XOS::TS::Surface;
using namespace XOS::TS::Surface::DeformationOps;
using namespace XOS::TS::Test;

/**
 * @brief Creates the same tilted source or target face as the independent fixture.
 * @param side Zero for the target, otherwise the sign of the source height.
 * @return Owned quad with a consistent positive Z orientation.
 */
std::shared_ptr<Mesh> Sheet(int side) {
    auto        mesh  = std::make_shared<Mesh>();
    const float scale = side ? 0.5f : 1.0f;
    for (auto xy : std::array<glm::vec2, 4>{
             {{-1, -1}, {1, -1}, {1, 1}, {-1, 1}}
    }) {
        const auto p = scale * xy;
        const auto z = side ? side * 0.5f + 0.0625f * p.x : 0.25f * p.x - 0.125f * p.y;
        mesh->AddVertex(p.x, p.y, z);
    }
    RequireSurface(
        mesh->AddQuad(Vertex(0), Vertex(1), Vertex(2), Vertex(3)).IsValid(),
        "Invalid reference plane");
    return mesh;
}

/**
 * @brief Evaluates one reference configuration and verifies source and target histories.
 * @param target Immutable tilted reference plane.
 * @param method Search policy index.
 * @param mode Side policy index.
 * @param side Source height sign.
 * @param weights Zero for full influence, one for partial and two for inverted weights.
 * @param emit Write the ordered coordinates for the independent comparison script.
 */
void Evaluate(const Mesh& target, int method, int mode, int side, int weights, bool emit) {
    constexpr std::array<float, 4> kWeights{0, 0.25f, 0.75f, 1};
    constexpr std::array<float, 3> kOffsets{0, 0.125f, -0.0625f};
    const auto                     parent = Sheet(side);
    LabelSurface(*parent, 17);
    const auto        saved = SurfaceState(*parent);
    auto              mesh  = parent->MakeSnapshot();
    ShrinkWrapOptions options;
    options.method_ = static_cast<ShrinkMethod>(method);
    options.mode_   = static_cast<ShrinkMode>(mode);
    options.offset_ = kOffsets[weights];
    if (weights) {
        options.weights_ = kWeights;
        options.invert_  = weights == 2;
    }
    if (options.method_ == ShrinkMethod::PROJECT) {
        options.axis_     = {0, 0, 1};
        options.negative_ = true;
        options.limit_    = weights == 1 ? 0.5f : 0;
    }
    RequireSurface(OP(mesh).ShrinkWrap(target, options), "Valid shrink wrap rejected");
    CheckTopology(*mesh, 1, 1);
    if (emit) {
        std::printf("%d,%d,%d,%d", method, mode, side, weights);
        for (auto v : mesh->Vertices()) {
            const auto& p = mesh->GetPosition(v);
            std::printf(",%.9g,%.9g,%.9g", p[0], p[1], p[2]);
        }
        std::puts("");
    }
    const auto redo   = mesh->MakeSnapshot();
    const auto result = SurfaceState(*mesh);
    *mesh             = *parent;
    RequireSurface(
        SurfaceState(*mesh) == saved, "Shrink wrap undo changed the original attributes");
    *mesh = *redo;
    RequireSurface(
        SurfaceState(*mesh) == result && SurfaceState(*parent) == saved,
        "Shrink wrap redo changed a retained version");
}

/**
 * @brief Exercises a collapsing result, invalid settings, missed rays and a threaded sheet.
 * @param target Reference quad shared across tests.
 */
void CheckFailures(const std::shared_ptr<Mesh>& target) {
    auto              mesh = Sheet(1);
    OP                edit(mesh);
    auto              saved = mesh->MakeSnapshot();
    ShrinkWrapOptions options;
    options.offset_ = std::numeric_limits<float>::quiet_NaN();
    RequireSurface(
        !edit.ShrinkWrap() && !edit.ShrinkWrap(*mesh) && !edit.ShrinkWrap(*target, options),
        "Invalid target or distance accepted");
    options = {};
    const std::array<float, 3> invalid{0, -1, 2};
    options.weights_ = invalid;
    RequireSurface(
        !edit.ShrinkWrap(*target, options) && mesh->SharesStateWith(*saved),
        "Invalid weights modified the surface");
    options         = {};
    options.method_ = ShrinkMethod::PROJECT;
    options.axis_   = {0, 0, 1};
    RequireSurface(
        edit.ShrinkWrap(*target, options) && mesh->SharesStateWith(*saved),
        "Missed forward ray modified the surface");
    edit.SetShrinkTarget(target);
    RequireSurface(
        edit.ShrinkWrap() && !mesh->SharesGeometryWith(*saved),
        "Bound target did not move the source");

    /*
     * Four vertices nearest to the same target slot would collapse a face.
     * Check the requested coordinates and diagnose the collapsed face separately.
     */
    options         = {};
    options.method_ = ShrinkMethod::NEAREST_VERTEX;
    for (auto v : mesh->Vertices()) {
        mesh->SetPosition(v, mesh->GetPosition(v) * 0.01f + Point(1, 1, 0));
    }
    saved = mesh->MakeSnapshot();
    RequireSurface(
        edit.ShrinkWrap(*target, options) && mesh->IsManifoldTopology() &&
            Doctor::Inspect(*mesh).degenerate_faces_.size() == 1,
        "Projection changed topology or lost the collapsed face");
    for (auto v : mesh->Vertices()) {
        RequireSurface(
            mesh->GetPosition(v) == target->GetPosition(Vertex(2)) &&
                mesh->GetPosition(v) != saved->GetPosition(v),
            "Nearest vertex projection or COW isolation failed");
    }

    /*
     * A larger mesh forces several worker ranges. Compare to the analytic plane.
     */
    auto grid = MakeSample(SampleKind::SHEET, 64, 48, false, 7);
    for (auto v : grid->Vertices()) {
        const auto id = v.Index();
        grid->SetPosition(v, Point((float(id % 65) - 32) / 64, (float(id / 65) - 24) / 48, 0.5f));
    }
    options         = {};
    options.method_ = ShrinkMethod::PROJECT;
    options.axis_   = {0, 0, -1};
    RequireSurface(OP(grid).ShrinkWrap(*target, options), "Parallel projection failed");
    for (auto v : grid->Vertices()) {
        const auto& p = grid->GetPosition(v);
        RequireSurface(
            std::abs(p[2] - 0.25f * p[0] + 0.125f * p[1]) < 1e-6f, "Off-plane projection result");
    }
    CheckTopology(*grid, 1, 1);
}

}

/**
 * @brief Runs 66 deterministic cases across three search modes and both sides.
 * @param argc Argument count.
 * @param argv Use --reference to export coordinates.
 * @return Zero after all projection and version checks pass.
 */
int main(int argc, char** argv) {
    const bool emit   = argc == 2 && std::string_view(argv[1]) == "--reference";
    const auto target = Sheet(0);
    LabelSurface(*target, 23);
    const auto saved = SurfaceState(*target);
    for (int method = 0; method < 3; ++method) {
        for (int mode = 0; mode < (method == 2 ? 1 : 5); ++mode) {
            for (int side : {1, -1}) {
                for (int weights = 0; weights < 3; ++weights) {
                    Evaluate(*target, method, mode, side, weights, emit);
                }
            }
        }
    }
    CheckFailures(target);
    RequireSurface(SurfaceState(*target) == saved, "Projection edited the target");
    return 0;
}
