/**
 * @file soup-integrity-test.cc
 * @brief Exercises oriented links, corrupt corner ranges and deterministic crease duplication.
 */

#include <soup/modifier/op.h>
#include <soup/soup.h>
#include <soup/tess/tess.h>
#include <soup/tess/triangulator.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <vector>

namespace {

using namespace XOS::TS;
using Faces = std::vector<std::vector<uint32_t>>;

/**
 * @brief Enforces the regression checks even in release builds.
 * @param valid Expected invariant.
 * @param message Explanation on failure.
 * @throws std::runtime_error If the observed state is invalid.
 */
void Require(bool valid, const char* message) {
    if (!valid) {
        throw std::runtime_error(message);
    }
}

/**
 * @brief Packs a test mesh without repairing deliberately damaged indices.
 * @param points Vertex coordinates.
 * @param faces Ordered polygon boundaries.
 * @return Independently owned soup with no normal cache.
 */
std::shared_ptr<Soup> Make(const std::vector<glm::vec3>& points, const Faces& faces) {
    auto mesh = std::make_shared<Soup>();
    mesh->Vertices().Resize(points.size());
    std::copy(points.begin(), points.end(), mesh->Vertices().Data());
    size_t size = 0;
    for (const auto& face : faces) {
        size += face.size();
    }
    mesh->FacesIndices().Resize(size);
    mesh->FacesVerticesCount().Resize(faces.size());
    auto* start = mesh->FacesIndices().Data();
    for (size_t i = 0; i < faces.size(); ++i) {
        mesh->FacesVerticesCount()[i] = static_cast<uint32_t>(faces[i].size());
        start                         = std::copy(faces[i].begin(), faces[i].end(), start);
    }
    return mesh;
}

/**
 * @brief Builds a closed tetrahedron with opposite halfedges on every shared edge.
 * @return Closed test solid.
 */
std::shared_ptr<Soup> Solid() {
    return Make(
        {
            {0, 0, 0},
            {1, 0, 0},
            {0, 1, 0},
            {0, 0, 1}
    },
        {{0, 2, 1}, {0, 1, 3}, {1, 2, 3}, {2, 0, 3}});
}

/**
 * @brief Requires failure to invalidate every observable result of a previous build.
 * @param mesh Input with one damaged face or range.
 */
void Reject(const std::shared_ptr<Soup>& mesh) {
    Require(!mesh->IsManifold(), "Damaged face accepted by the manifold audit");
    SoupTrianglesIndicesContainer indices;
    const auto                    valid = Solid();
    for (bool threads : {false, true}) {
        Require(
            SoupTriangulator::Perform(valid.get(), &indices, threads) &&
                !SoupTriangulator::Perform(
                    mesh.get(), &indices, threads, TriangulationMode::CHECKED) &&
                indices.Empty() && !indices.FaceIndicesStart().Count() &&
                !indices.FaceIndicesCount().Count() &&
                !SoupTriangulator::ToMesh3D(mesh.get(), threads, TriangulationMode::CHECKED),
            "Modeling triangulation retained partial ranges");
    }
    SoupTess result;
    for (bool split : {false, true}) {
        Require(result.Build(Solid(), 45, split), "Cannot seed valid output");
        Require(
            !result.Build(mesh, 45, split, TriangulationMode::CHECKED) && result.Empty() &&
                result.Vertices().empty() && result.Indices().empty() &&
                result.VerticesNormal().empty() && result.SourceVertexIndices().empty() &&
                !result.Error().empty(),
            "Tessellation retained stale output or omitted a failed face");
    }
}

/**
 * @brief Distinguishes a single path or cycle from several fans touching at one point.
 */
void CheckLinks() {
    auto solid = Solid();
    Require(solid->IsManifold() && solid->IsManifoldSurface(true), "Closed tetrahedron rejected");
    solid->MarkNonmanifold();
    Require(!solid->IsManifold(), "Explicit damage mark ignored");
    solid->MarkNonmanifold(false);
    solid->ResizeLooseEdges(1);
    solid->LooseEdgesIndices()[1] = 1;
    Require(!solid->IsManifold(), "Dangling edge accepted");
    const std::vector<glm::vec3> points = {
        { 0, 0, 0},
        { 1, 0, 0},
        { 0, 1, 0},
        { 0, 0, 1},
        {-1, 0, 0}
    };
    auto open = Make(
        {
            {0, 0, 0},
            {1, 0, 0},
            {0, 1, 0},
            {0, 0, 1}
    },
        {{0, 1, 2}, {1, 0, 3}});
    Require(open->IsManifold() && !open->IsManifoldSurface(true), "Open fan misclassified");
    std::swap(open->FacesIndices()[3], open->FacesIndices()[4]);
    Require(!open->IsManifold(), "Two incident faces use the same directed edge");
    Require(
        !Make(
             points,
             {
                 {0, 1, 2},
                 {0, 3, 4}
    })
             ->IsManifold(),
        "Two boundary fans touch at a point");
    Require(
        !Make(
             points,
             {
                 {0, 1, 2},
                 {1, 0, 3},
                 {0, 1, 4}
    })
             ->IsManifold(),
        "Three incident faces accepted");
    Require(
        !Make(
             points,
             {
                 {0, 1, 2},
                 {1, 0, 3}
    })
             ->IsManifold(),
        "Isolated vertex accepted");

    /*
     * Each edge below has exactly two opposite uses. Only a vertex-link audit
     * distinguishes two joined shells from a closed two-manifold.
     */
    const auto pinched = Make(
        {
            { 0,  0,  0},
            { 1,  0,  0},
            { 0,  1,  0},
            { 0,  0,  1},
            {-1,  0,  0},
            { 0, -1,  0},
            { 0,  0, -1}
    },
        {{0, 2, 1}, {0, 1, 3}, {1, 2, 3}, {2, 0, 3}, {0, 5, 4}, {0, 4, 6}, {4, 5, 6}, {5, 0, 6}});
    Require(
        !pinched->IsManifold() && !pinched->IsManifoldSurface(true),
        "Two closed shells may not share a single vertex");
}

/**
 * @brief Checks malformed faces, a valid padded layout and a nonzero-area crossing.
 */
void CheckFaces() {
    auto mesh                = Solid();
    mesh->FacesIndices()[10] = UINT32_MAX;
    Reject(mesh);
    mesh->CalcFacesNormal();
    mesh->CalcVerticesNormal();
    Require(
        !mesh->HasFacesNormal() && !mesh->HasVerticesNormal(), "Invalid normal cache published");
    mesh                          = Solid();
    mesh->FacesVerticesCount()[2] = UINT32_MAX;
    Reject(mesh);
    mesh                          = Solid();
    mesh->FacesVerticesCount()[0] = 2;
    Reject(mesh);
    mesh = Solid();
    mesh->CalcFacesVerticesStart();
    mesh->FacesVerticesStart()[3] = 7;
    Reject(mesh);
    mesh                  = Solid();
    mesh->Vertices()[2].z = std::numeric_limits<float>::quiet_NaN();
    Reject(mesh);
    mesh                = Solid();
    mesh->Vertices()[1] = mesh->Vertices()[0];
    Reject(mesh);
    Reject(Make(
        {
            {0, 0, 0},
            {1, 0, 0},
            {2, 0, 0}
    },
        {{0, 1, 2}}));
    Reject(Make(
        {
            {0, 0, 0},
            {2, 0, 0},
            {2, 2, 0},
            {0, 1, 0}
    },
        {{0, 1, 2, 1, 3}}));
    Reject(Make(
        {
            {0, 0, 0},
            {3, 2, 0},
            {0, 2, 0},
            {1, 0, 0}
    },
        {{0, 1, 2, 3}}));
    Reject(Make(
        {
            { 0,  3, 0},
            { 3,  1, 0},
            { 2, -3, 0},
            {-2, -3, 0},
            {-3,  1, 0}
    },
        {{0, 2, 4, 1, 3}}));

    /*
     * A padding slot must never be mistaken for a corner of the second face.
     */
    auto padded = Make(
        {
            {0, 0, 0},
            {1, 0, 0},
            {1, 1, 0},
            {0, 1, 0}
    },
        {{0, 1, 2}, {0, 2, 3}});
    padded->FacesIndices().Resize(7);
    padded->FacesIndices()[3] = 1;
    padded->FacesIndices()[4] = 0;
    padded->FacesIndices()[5] = 2;
    padded->FacesIndices()[6] = 3;
    padded->CalcFacesVerticesStart();
    padded->FacesVerticesStart()[1] = 4;
    SoupTess result;
    Require(
        padded->IsManifold() && result.Build(padded, 45, false) && result.Indices().size() == 6 &&
            result.Indices()[3] == 0 && result.Indices()[5] == 3,
        "Explicit face offset was ignored");
    SoupTrianglesIndicesContainer indices;
    Require(
        SoupTriangulator::Perform(padded.get(), &indices, true) && indices.Indices()[3] == 0 &&
            indices.Indices()[5] == 3 && indices.FaceIndicesStart()[1] == 3 &&
            indices.FaceIndicesCount()[1] == 3,
        "Padded modeling mesh lost its second face");

    /*
     * A clockwise concave ring must remain clockwise after projection.
     */
    auto reversed = Make(
        {
            {0, 0, 0},
            {2, 0, 0},
            {2, 2, 0},
            {1, 1, 0},
            {0, 2, 0}
    },
        {{4, 3, 2, 1, 0}});
    Require(
        SoupTriangulator::Perform(reversed.get(), &indices, true) && indices.FacesCount() == 3,
        "Incomplete concave ring");
    for (size_t i = 0; i < 9; i += 3) {
        const auto* tri    = indices.Indices().Data() + i;
        const auto  points = reversed->Vertices().View();
        Require(
            glm::cross(points[tri[1]] - points[tri[0]], points[tri[2]] - points[tri[0]]).z < 0,
            "Clipping reversed a face");
    }
    padded->CalcVerticesNormal();
    for (auto normal : padded->VerticesNormal().View()) {
        Require(normal == glm::vec3(0, 0, 1), "Incorrect padded face normals");
    }
    const auto small = Make(
        {
            {     0,      0, 0},
            {1e-12f,      0, 0},
            {     0, 1e-12f, 0}
    },
        {{0, 1, 2}});
    Require(
        small->IsManifold() && result.Build(small) && result.VerticesNormal()[0].z > 0.99f,
        "Valid microscopic triangle disappeared");
    Require(
        !result.Build(small, std::numeric_limits<float>::quiet_NaN(), true) && result.Empty() &&
            result.Vertices().empty(),
        "Invalid crease angle accepted");
}

/**
 * @brief Guards in-place edits against invalid transforms or interrupted callbacks.
 */
void CheckTransforms() {
    auto mesh = Solid();
    mesh->CalcVerticesNormal();
    auto      saved = mesh->Duplicate();
    SoupOP    op(mesh.get());
    glm::mat4 projection(1);
    projection[0][3] = -1;
    op.Transform(projection);
    op.Transform(glm::mat4(0));
    size_t calls = 0;
    try {
        op.Transform([&](const glm::vec3& point) {
            if (++calls == 3) {
                throw std::runtime_error("Cancelled edit");
            }
            return point + glm::vec3(1);
        });
    } catch (const std::runtime_error&) {
        Require(calls == 3, "Unexpected callback error");
    }
    Require(
        calls == 3 && mesh->HasVerticesNormal() && mesh->HasFacesNormal() &&
            std::ranges::equal(saved->Vertices().View(), mesh->Vertices().View()),
        "Rejected transform partially modified the mesh");
    projection[0][3] = 1;
    op.Transform(projection);
    Require(
        mesh->Vertices()[1].x == 0.5f && !mesh->HasVerticesNormal() && !mesh->HasFacesNormal(),
        "Valid projective transform failed to invalidate normals");
}

/**
 * @brief Exercises parallel position grouping across seams, late failure and scratch reuse.
 */
void CheckRebuild() {
    constexpr uint32_t     kSquares = 4096;
    std::vector<glm::vec3> points;
    Faces                  faces;
    for (uint32_t i = 0; i < kSquares; ++i) {
        const float x = static_cast<float>(2 * i);
        points.insert(
            points.end(),
            {
                {    x,    0,    0},
                {x + 1,    0,    0},
                {x + 1,    1,    0},
                {x + 1,    1, -0.f},
                {    x,    1,    0},
                {    x, -0.f,    0}
        });
        faces.push_back({6 * i, 6 * i + 1, 6 * i + 2});
    }
    for (uint32_t i = 0; i < kSquares; ++i) {
        faces.push_back({6 * i + 5, 6 * i + 3, 6 * i + 4});
    }
    auto     mesh = Make(points, faces);
    SoupTess result;
    for (unsigned repeat = 0; repeat < 8; ++repeat) {
        Require(
            result.Build(mesh, 45, true) && result.Vertices().size() == 4 * kSquares,
            "Coincident seam grouping changed");
        const auto ids    = result.Indices();
        const auto source = result.SourceVertexIndices();
        for (uint32_t i = 0; i < kSquares; ++i) {
            const auto j = 3 * (kSquares + i);
            Require(
                ids[j] == 4 * i && ids[j + 1] == 4 * i + 2 && ids[j + 2] == 4 * i + 3 &&
                    source[4 * i] == 6 * i && source[4 * i + 2] == 6 * i + 2 &&
                    source[4 * i + 3] == 6 * i + 4,
                "Concurrent grouping changed source order");
        }
    }
    mesh->FacesIndices().View().back() = UINT32_MAX;
    Reject(mesh);
    Require(!result.Build(mesh) && result.Empty(), "Late failed batch exposed partial output");
    result.Clear();
    Require(
        result.Build(Solid(), 45, true) && result.Indices().size() == 12, "Scratch reset failed");
}

}

/**
 * @brief Runs all integrity regressions in either parallel configuration.
 * @return Zero after all requirements hold.
 */
int main() {
    CheckLinks();
    CheckFaces();
    CheckTransforms();
    CheckRebuild();
    return 0;
}
