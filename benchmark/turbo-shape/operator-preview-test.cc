/**
 * @file operator-preview-test.cc
 * @brief Compares interactive Soup updates to fresh evaluations and original coordinates.
 */

#include "surface-sample.h"

#include <convert/soup.h>
#include <convert/surface-mesh.h>
#include <soup/modifier/op.h>
#include <soup/modifier/op-contort-context.h>
#include <soup/modifier/op-normal-offset-context.h>
#include <soup/modifier/op-percent-offset-context.h>
#include <soup/modifier/op-taper-context.h>
#include <surface/doctor/doctor.h>
#include <surface/embedded/shapes.h>

#include <algorithm>
#include <limits>

namespace {
using namespace XOS::TS;
using namespace XOS::TS::Test;
using Math3D::CoordinateDir;

/**
 * @brief Requires exact agreement of every point, face degree and corner index.
 * @param result Actual Soup.
 * @param reference Independently evaluated geometry.
 */
void Same(const Soup& result, const Soup& reference) {
    RequireSurface(
        std::ranges::equal(result.Vertices().View(), reference.Vertices().View()) &&
            std::ranges::equal(result.FacesIndices().View(), reference.FacesIndices().View()) &&
            std::ranges::equal(
                result.FacesVerticesCount().View(), reference.FacesVerticesCount().View()),
        "Preview changed the geometry or accumulated rounding error");
}

/**
 * @brief Reads the active absolute parameter independently of its setter.
 * @param context Retained interactive operation.
 * @return The last accepted parameter.
 */
float Value(const auto& context) {
    if constexpr (requires { context.Offset(); }) {
        return context.Offset();
    } else if constexpr (requires { context.GetRotateAngle(); }) {
        return context.GetRotateAngle();
    } else {
        return context.PercentOffset();
    }
}

/**
 * @brief Moves a preview to an absolute parameter value.
 * @param context Retained interactive operation.
 * @param amount Displacement, rotation in degrees or blending weight.
 */
void Update(auto& context, float amount) {
    if constexpr (requires { context.SetOffset(amount); }) {
        context.SetOffset(amount);
    } else if constexpr (requires { context.RotateTo(amount); }) {
        context.RotateTo(amount);
    } else {
        context.SetPercentOffset(amount);
    }
}

/**
 * @brief Verifies repeated previews, cross-object rejection, cache invalidation and exact reset.
 * @tparam Context Retained edit state.
 * @param source Immutable reference geometry.
 * @param apply Function applying the tested operator.
 * @param scale Scale of the preview parameters.
 * @param closed Whether the input is a closed solid.
 */
template <class Context>
void Compare(
    const std::shared_ptr<Soup>& source,
    const auto&                  apply,
    float                        scale  = 1,
    bool                         closed = true) {
    auto    mesh = source->Duplicate();
    Context context(mesh);
    RequireSurface(context.GetPtr() == &context, "Wrong preview handle");
    Update(context, 0.1f);
    RequireSurface(Value(context) == 0, "Uninitialized preview changed");
    SoupOP     edit(mesh.get());
    const auto invalid = std::numeric_limits<float>::quiet_NaN();
    RequireSurface(!apply(edit, invalid, &context), "Nonfinite operation accepted");
    RequireSurface(apply(edit, .04f * scale, &context), "Failed to initialize preview");
    RequireSurface(Value(context) == .04f * scale, "Wrong initial parameter");
    SoupOP other(source.get());
    RequireSurface(
        !apply(other, .1f, &context) && Value(context) == .04f * scale, "Wrong owner accepted");
    for (auto value : {.15f, .02f, .11f, .07f}) {
        auto        expected = source->Duplicate();
        SoupOP      direct(expected.get());
        const float amount = value * scale;
        RequireSurface(apply(direct, amount, nullptr), "Direct evaluation failed");
        mesh->CalcVerticesNormalIfNeed();
        Update(context, amount);
        RequireSurface(!mesh->HasFacesNormal() && !mesh->HasVerticesNormal(), "Stale normals");
        Update(context, amount);
        Update(context, invalid);
        RequireSurface(Value(context) == amount, "Invalid preview changed parameter");
        Same(*mesh, *expected);
        RequireSurface(mesh->IsManifoldSurface(closed), "Invalid preview fan");
        if (closed) {
            const auto result = Convert::SoupConversion::ToMesh(mesh.get());
            RequireSurface(
                result && Surface::Doctor::Inspect(*result).IsClean(), "Invalid preview solid");
        }
    }
    Update(context, 0);
    Same(*mesh, *source);
    mesh->Vertices().Resize(mesh->VerticesCount() + 1);
    const auto changed = mesh->Duplicate();
    Update(context, .1f);
    RequireSurface(Value(context) == 0, "Stale preview applied");
    Same(*mesh, *changed);
}

/**
 * @brief Checks invalid owners and collapsed candidates while preserving the previous preview.
 */
void CheckRejection() {
    auto             mesh = Convert::SurfaceMesh::ToSoup(Surface::Shapes::Hexahedron().get());
    SoupOP           op(mesh.get());
    SoupTaperContext taper(mesh);
    const auto       saved = mesh->Duplicate();
    RequireSurface(!op.Taper(1, CoordinateDir::PX, &taper), "Collapsed cap published");
    Same(*mesh, *saved);
    RequireSurface(op.Taper(.2f, CoordinateDir::PX, &taper), "Taper failed");
    const auto previous = mesh->Duplicate();
    taper.SetPercentOffset(1);
    RequireSurface(taper.PercentOffset() == .2f, "Failed preview replaced the parameter");
    Same(*mesh, *previous);
    taper.SetPercentOffset(-1);
    Same(*mesh, *saved);
    mesh->FacesIndices().View().back() = UINT32_MAX;
    RequireSurface(!op.Smoothing(.1f, nullptr) && !op.NormalOffset(.1f), "Broken index accepted");
    SoupOP empty;
    RequireSurface(
        !empty.Cubization(.1f) && !empty.Sphericize(.1f) && !empty.Contort(1, CoordinateDir::PZ) &&
            !empty.Taper(.1f, CoordinateDir::PX),
        "Empty operation accepted");
}

/**
 * @brief Ensures context constructors fail before storing a null owner.
 * @tparam Context Preview type.
 */
template <class Context>
void NullOwner() {
    try {
        Context context(nullptr);
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error("Null context owner accepted");
}
}

/**
 * @brief Tests all directional variants and an odd grid with a skipped bounding-box center.
 * @return Zero after verifying the six preview operations.
 */
int main() {
    NullOwner<SoupPercentOffsetContext>();
    NullOwner<SoupNormalOffsetContext>();
    NullOwner<SoupTaperContext>();
    NullOwner<SoupContortContext>();
    CheckRejection();
    const auto mesh = Convert::SurfaceMesh::ToSoup(Surface::Shapes::Icosahedron().get());
    mesh->SetPosition(0, mesh->GetPosition(0) * .9f);
    const auto cube = [](SoupOP& op, float value, SoupPercentOffsetContext* state) {
        return op.Cubization(value, state);
    };
    const auto offset = [](SoupOP& op, float value, SoupNormalOffsetContext* state) {
        return op.NormalOffset(value, state);
    };
    Compare<SoupNormalOffsetContext>(mesh, offset);
    Compare<SoupPercentOffsetContext>(mesh, cube);
    Compare<SoupPercentOffsetContext>(
        mesh, [](SoupOP& op, float value, SoupPercentOffsetContext* state) {
            return op.Sphericize(value, state);
        });
    Compare<SoupPercentOffsetContext>(
        mesh, [](SoupOP& op, float value, SoupPercentOffsetContext* state) {
            return op.Smoothing(value, state);
        });
    for (auto axis :
         {CoordinateDir::PX,
          CoordinateDir::NX,
          CoordinateDir::PY,
          CoordinateDir::NY,
          CoordinateDir::PZ,
          CoordinateDir::NZ}) {
        Compare<SoupTaperContext>(mesh, [axis](SoupOP& op, float value, SoupTaperContext* state) {
            return op.Taper(value, axis, state);
        });
        Compare<SoupContortContext>(
            mesh,
            [axis](SoupOP& op, float value, SoupContortContext* state) {
                return op.Contort(value, axis, state);
            },
            20);
    }

    auto sheet = MakeSample(SampleKind::SHEET, 104, 104, false, 0);
    for (auto v : sheet->Vertices()) {
        const auto p = sheet->GetPosition(v);
        sheet->SetPosition(v, Surface::Point(p[0], p[1], p[0] - p[1]));
    }
    const auto large = Convert::SurfaceMesh::ToSoup(sheet.get());
    Compare<SoupPercentOffsetContext>(large, cube, 1, false);
    Compare<SoupNormalOffsetContext>(large, offset, 1, false);
    return 0;
}
