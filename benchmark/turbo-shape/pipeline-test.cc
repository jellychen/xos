/**
 * @file pipeline-test.cc
 * @brief Round trips among polygon, surface, triangle, solid, hull and volume representations.
 */

#include <bvh/bvh.h>
#include <bvh/convex-hull.h>
#include <convert/convert.h>
#include <boolean/csg-polygon.h>
#include <soup/embedded/shapes.h>
#include <soup/soup-builder.h>
#include <soup/parameterization/uv.h>
#include <soup/soup-stitched-edges.h>
#include <soup/soup-face-iterator.h>
#include <soup/subdivision/subdivision.h>
#include <surface/mesh.h>
#include <surface/operator/chamfer/e/op.h>
#include <tris/tris.h>
#include <voxels/csg.h>
#include <voxels/initialize.h>

#include <stdexcept>

namespace {
using namespace XOS::TS;

/**
 * @brief Reports a failed invariant in the pipeline test.
 * @param value Value to store or compare.
 * @param message Message.
 */
void Verify(bool value, const char* message) {
    if (!value) {
        throw std::runtime_error(message);
    }
}

/**
 * @brief Checks the mesh.
 * @param cube Cube.
 */
void CheckMesh(Soup& cube) {
    auto mesh = Convert::SoupConversion::ToMesh(&cube);
    Verify(mesh && mesh->FacesCount() == 6, "soup to surface");
    auto                              copy = mesh->MakeSnapshot();
    Surface::Chamfer::E::BevelOptions options;
    options.width_          = 0.1f;
    options.segments_count_ = 3;
    const Surface::Edge edge(0);
    auto                beveled = Surface::Chamfer::E::BevelEdges(mesh.get(), {&edge, 1}, &options);
    Verify(beveled && beveled->FacesCount() > 6 && mesh->FacesCount() == 6, "bevel with snapshot");
    auto hull = Convert::SurfaceMesh::ToConvex(copy.get());
    Verify(hull && hull->Faces().size() == 12, "surface hull");
    auto      tree = Convert::Convex::ToBvh(hull.get());
    glm::vec3 closest;
    Verify(
        tree && tree->Closest({0, 0, 3}, &closest) && std::abs(closest.z - 1) < 1e-5f,
        "hull to BVH");
    auto solid = Convert::Convex::ToCsgPolygon(hull.get());
    Verify(solid && solid->FacesCount() == 12, "hull to solid");
    auto polygon = Convert::PolygonConversion::ToSoup(solid.get());
    Verify(polygon && polygon->Check() && polygon->FacesCount() == 12, "solid to soup");
    auto tris = Tris::MakeFromSoup(&cube);
    Verify(tris && tris->IndicesCount() == 36, "triangle extraction");
    auto repaired = tris->FixManifoldAndToSoup();
    Verify(repaired && repaired->Check() && repaired->FacesCount() == 12, "manifold repair");
    Soup refined;
    Verify(
        SoupSubdivision::Perform(&cube, &refined, 1) && refined.Check() &&
            refined.FacesCount() == 24,
        "subdivision");
}

/**
 * @brief Checks the unwrap.
 */
void CheckUnwrap() {
    Soup cube;
    SoupShapes::Cube(&cube, 2, 2, 2);
    SoupStitchedEdges seams;
    SoupFaceIterator  face(&cube);
    do {
        const auto  count = face.GetVerticesCount();
        const auto* ids   = face.GetVerticesIndicesBuffer();
        for (size_t i = 0; i < count; ++i) {
            seams.Add(ids[i], ids[(i + 1) % count]);
        }
    } while (face.Next());
    SoupUV unwrap(&cube);
    Verify(unwrap.Accurate(&seams) && cube.HasFacesVerticesUV(), "cut cube unwrap");
    const auto& coords = cube.FacesVerticesUv();
    Verify(coords.Count() == 24, "corner count");
    for (size_t i = 0; i < coords.Count(); ++i) {
        Verify(std::isfinite(coords.At(i).x) && std::isfinite(coords.At(i).y), "non-finite UV");
    }
    const auto original       = coords.At(0);
    cube.FacesIndices().At(0) = cube.FacesIndices().At(1);
    Verify(
        !unwrap.Accurate(&seams) && cube.HasFacesVerticesUV() && coords.At(0) == original,
        "failed unwrap discarded original UV");
}

/**
 * @brief Checks the wire.
 */
void CheckWire() {
    Soup wire;
    wire.Vertices().Resize(3);
    wire.SetPosition(0, {0, 0, 0});
    wire.SetPosition(1, {1, 0, 0});
    wire.SetPosition(2, {1, 1, 0});
    wire.ResizeLooseEdges(2);

    /*
     * Edges.
     */
    constexpr std::array<uint32_t, 4> kEdges = {0, 1, 1, 2};
    std::copy(kEdges.begin(), kEdges.end(), wire.LooseEdgesIndices().Data());
    auto mesh = Convert::SoupConversion::ToMesh(&wire);
    Verify(mesh && mesh->EdgesCount() == 2 && mesh->FacesCount() == 0, "loose edges");
    auto result = Convert::SurfaceMesh::ToSoup(mesh.get());
    Verify(
        result && result->Check() && result->LooseEdgesIndices().Count() == 4, "wire round trip");
}

/**
 * @brief Checks the volume.
 * @param cube Cube.
 */
void CheckVolume(Soup& cube) {
    InitializeVoxelContext();
    auto grid = Convert::SoupConversion::ToVoxels(&cube, 0.125f, 3);
    Verify(grid && !grid->Empty(), "voxelize");
    auto offset = grid->DeepClone();
    Verify(offset.Offset(0.1f), "offset volume");
    Voxels result;
    Verify(VoxelsCSGBoolean::Union(grid.get(), &offset, &result), "volume union");
    auto extracted = Convert::VoxelConversion::ToSoup(&result);
    Verify(extracted && extracted->Check() && !extracted->Empty(), "volume extraction");
}
}

/**
 * @brief Runs the regression cases and reports any violated invariants.
 * @return Zero when the checks complete successfully.
 */
int main() {
    Soup cube;
    SoupShapes::Cube(&cube, 2, 2, 2);
    CheckMesh(cube);
    CheckWire();
    CheckUnwrap();
    CheckVolume(cube);
}
