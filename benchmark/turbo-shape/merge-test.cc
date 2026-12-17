/**
 * @file merge-test.cc
 * @brief Regression coverage for merge.
 */
#ifdef NDEBUG
#undef NDEBUG
#endif

#include <surface/operator/vertex/op.h>

#include <cassert>
#include <cmath>
#include <numbers>

using namespace XOS::TS::Surface;
using XOS::TS::Surface::VertexOps::OP;

namespace {

/**
 * @brief Exercises vertex at position in the merge test.
 * @param mesh Surface mesh borrowed for the operation.
 * @param position Position in model coordinates.
 * @return Vertex at position.
 */
Vertex VertexAtPosition(const Mesh* mesh, const Point& position) {
    assert(mesh);
    Vertex result;
    size_t count = 0;
    for (const auto vertex : mesh->Vertices()) {
        if (Norm(mesh->GetPosition(vertex) - position) < 1e-6) {
            result = vertex;
            ++count;
        }
    }
    assert(count == 1);
    return result;
}

/**
 * @brief Creates the polygon.
 * @param count Number of entries to process.
 * @return Shared result, or null when the input cannot be converted.
 */
std::shared_ptr<Mesh> MakePolygon(const size_t count) {
    assert(count >= 3);
    auto                mesh = std::make_shared<Mesh>();
    std::vector<Vertex> vertices;
    vertices.reserve(count);
    for (size_t index = 0; index < count; ++index) {
        const double angle = 2.0 * std::numbers::pi_v<double> * index / count;
        vertices.push_back(mesh->AddVertex(
            Point(static_cast<Scalar>(std::cos(angle)), static_cast<Scalar>(std::sin(angle)), 0)));
    }
    mesh->AddFace(vertices);
    return mesh;
}

/**
 * @brief Appends the cube.
 * @param mesh Surface mesh borrowed for the operation.
 * @param x X component.
 */
void AppendCube(Mesh* mesh, const Scalar x) {
    assert(mesh);
    assert(std::isfinite(x));
    const Vertex vertices[] = {
        mesh->AddVertex(Point(x - 1, -1, -1)),
        mesh->AddVertex(Point(x + 1, -1, -1)),
        mesh->AddVertex(Point(x + 1, 1, -1)),
        mesh->AddVertex(Point(x - 1, 1, -1)),
        mesh->AddVertex(Point(x - 1, -1, 1)),
        mesh->AddVertex(Point(x + 1, -1, 1)),
        mesh->AddVertex(Point(x + 1, 1, 1)),
        mesh->AddVertex(Point(x - 1, 1, 1)),
    };
    assert(mesh->AddFace({vertices[3], vertices[2], vertices[1], vertices[0]}).IsValid());
    assert(mesh->AddFace({vertices[4], vertices[5], vertices[6], vertices[7]}).IsValid());
    assert(mesh->AddFace({vertices[0], vertices[1], vertices[5], vertices[4]}).IsValid());
    assert(mesh->AddFace({vertices[1], vertices[2], vertices[6], vertices[5]}).IsValid());
    assert(mesh->AddFace({vertices[2], vertices[3], vertices[7], vertices[6]}).IsValid());
    assert(mesh->AddFace({vertices[3], vertices[0], vertices[4], vertices[7]}).IsValid());
}

/**
 * @brief Creates the octahedron.
 * @return Shared result, or null when the input cannot be converted.
 */
std::shared_ptr<Mesh> MakeOctahedron() {
    auto         mesh       = std::make_shared<Mesh>();
    const Vertex vertices[] = {
        mesh->AddVertex(Point(0, 0, 1)),
        mesh->AddVertex(Point(0, 0, -1)),
        mesh->AddVertex(Point(1, 0, 0)),
        mesh->AddVertex(Point(0, 1, 0)),
        mesh->AddVertex(Point(-1, 0, 0)),
        mesh->AddVertex(Point(0, -1, 0)),
    };
    assert(mesh->AddFace({vertices[0], vertices[2], vertices[3]}).IsValid());
    assert(mesh->AddFace({vertices[0], vertices[3], vertices[4]}).IsValid());
    assert(mesh->AddFace({vertices[0], vertices[4], vertices[5]}).IsValid());
    assert(mesh->AddFace({vertices[0], vertices[5], vertices[2]}).IsValid());
    assert(mesh->AddFace({vertices[1], vertices[3], vertices[2]}).IsValid());
    assert(mesh->AddFace({vertices[1], vertices[4], vertices[3]}).IsValid());
    assert(mesh->AddFace({vertices[1], vertices[5], vertices[4]}).IsValid());
    assert(mesh->AddFace({vertices[1], vertices[2], vertices[5]}).IsValid());
    return mesh;
}

/**
 * @brief Checks no change.
 */
void TestNoChange() {
    auto mesh = MakePolygon(4);
    OP   op(mesh);
    assert(!op.Merge({}));
    const Vertex singleton[] = {Vertex(0)};
    const Vertex duplicate[] = {Vertex(0), Vertex(0)};
    const Vertex invalid[]   = {Vertex(0), Vertex(99)};
    assert(!op.Merge(singleton));
    assert(!op.Merge(duplicate));
    assert(!op.Merge(invalid));
    assert(mesh->VerticesCount() == 4);
    assert(mesh->FacesCount() == 1);
}

/**
 * @brief Checks adjacent vertices on ngon and properties.
 */
void TestAdjacentVerticesOnNgonAndProperties() {
    auto mesh       = MakePolygon(5);
    auto selected   = mesh->EnsureVertexProperty<bool>("v:selected", false);
    auto vertexId   = mesh->EnsureVertexProperty<int>("v:test-id", -1);
    auto faceId     = mesh->EnsureFaceProperty<int>("f:test-id", -1);
    auto halfedgeId = mesh->EnsureHalfedgeProperty<int>("h:test-id", -1);
    auto edgeId     = mesh->EnsureEdgeProperty<int>("e:test-id", -1);
    for (const auto vertex : mesh->Vertices()) {
        vertexId.Set(vertex, static_cast<int>(vertex.Index()));
    }

    for (const auto face : mesh->Faces()) {
        faceId.Set(face, 42);
        for (const auto halfedge : mesh->Halfedges(face)) {
            halfedgeId.Set(halfedge, 100 + static_cast<int>(mesh->ToVertex(halfedge).Index()));
            edgeId.Set(
                mesh->GetEdge(halfedge), 200 + static_cast<int>(mesh->GetEdge(halfedge).Index()));
        }
    }

    /*
     * Merge arguments, not the unrelated legacy selection property, define the input.
     */
    selected.Set(Vertex(4), true);
    const Vertex vertices[] = {Vertex(0), Vertex(1)};
    const Point  expected =
        (mesh->GetPosition(Vertex(0)) + mesh->GetPosition(Vertex(1))) * Scalar(0.5);
    const auto snapshot = mesh->MakeSnapshot();

    OP op(mesh);
    assert(op.Merge(vertices) == mesh);
    assert(mesh->VerticesCount() == 4);
    assert(mesh->FacesCount() == 1);
    const auto merged = VertexAtPosition(mesh.get(), expected);
    assert(Norm(mesh->GetPosition(merged) - expected) < 1e-6);
    assert(mesh->GetVertexProperty<int>("v:test-id")[merged] == 0);
    const auto resultSelected = mesh->GetVertexProperty<bool>("v:selected");
    size_t     selectedCount  = 0;
    for (const auto vertex : mesh->Vertices()) {
        if (resultSelected[vertex]) {
            ++selectedCount;
            assert(Norm(mesh->GetPosition(vertex) - snapshot->GetPosition(Vertex(4))) < 1e-6);
        }
    }
    assert(selectedCount == 1);
    assert(snapshot->VerticesCount() == 5);
    assert(snapshot->FacesCount() == 1);
    const auto face = *mesh->FacesBegin();
    assert(mesh->Valence(face) == 4);
    assert(mesh->GetFaceProperty<int>("f:test-id")[face] == 42);
    const auto resultHalfedgeId = mesh->GetHalfedgeProperty<int>("h:test-id");
    const auto resultEdgeId     = mesh->GetEdgeProperty<int>("e:test-id");
    for (const auto halfedge : mesh->Halfedges(face)) {
        assert(resultHalfedgeId[halfedge] >= 100);
        assert(resultEdgeId[mesh->GetEdge(halfedge)] >= 200);
    }
}

/**
 * @brief Checks connected multi vertex cluster.
 */
void TestConnectedMultiVertexCluster() {
    auto         mesh       = MakePolygon(6);
    const Vertex vertices[] = {Vertex(0), Vertex(1), Vertex(2)};
    const Point  expected   = (mesh->GetPosition(Vertex(0)) + mesh->GetPosition(Vertex(1)) +
                            mesh->GetPosition(Vertex(2))) /
                           Scalar(3);

    OP op(mesh);
    assert(op.Merge(vertices) == mesh);
    assert(mesh->VerticesCount() == 4);
    assert(mesh->FacesCount() == 1);
    const auto merged = VertexAtPosition(mesh.get(), expected);
    assert(Norm(mesh->GetPosition(merged) - expected) < 1e-6);
    assert(mesh->Valence(*mesh->FacesBegin()) == 4);
}

/**
 * @brief Checks triangle contraction is atomic failure.
 */
void TestTriangleContractionIsAtomicFailure() {
    auto         mesh       = MakePolygon(3);
    const Vertex vertices[] = {Vertex(0), Vertex(1)};
    OP           op(mesh);
    assert(!op.Merge(vertices));
    assert(mesh->FacesCount() == 1);
    assert(mesh->VerticesCount() == 3);
}

/**
 * @brief Checks non consecutive polygon selection is atomic failure.
 */
void TestNonConsecutivePolygonSelectionIsAtomicFailure() {
    auto         mesh       = MakePolygon(5);
    const Vertex vertices[] = {Vertex(0), Vertex(2)};
    OP           op(mesh);
    assert(!op.Merge(vertices));
    assert(mesh->FacesCount() == 1);
    assert(mesh->VerticesCount() == 5);
    assert(mesh->Valence(*mesh->FacesBegin()) == 5);
}

/**
 * @brief Checks closed quad mesh.
 */
void TestClosedQuadMesh() {
    auto mesh = std::make_shared<Mesh>();
    AppendCube(mesh.get(), 0);
    const Vertex vertices[] = {Vertex(0), Vertex(1)};
    const Point  expected =
        (mesh->GetPosition(Vertex(0)) + mesh->GetPosition(Vertex(1))) * Scalar(0.5);
    OP op(mesh);
    assert(op.Merge(vertices) == mesh);
    assert(mesh->VerticesCount() == 7);
    assert(mesh->FacesCount() == 6);
    const auto merged = VertexAtPosition(mesh.get(), expected);
    assert(mesh->IsManifold(merged));
    for (const auto face : mesh->Faces()) {
        assert(mesh->Valence(face) >= 3);
    }

    for (const auto edge : mesh->Edges()) {
        assert(!mesh->IsBoundary(edge));
    }
}

/**
 * @brief Checks closed triangular mesh.
 */
void TestClosedTriangularMesh() {
    auto         mesh       = MakeOctahedron();
    const Vertex vertices[] = {Vertex(0), Vertex(2)};
    const Point  expected =
        (mesh->GetPosition(Vertex(0)) + mesh->GetPosition(Vertex(2))) * Scalar(0.5);
    OP op(mesh);
    assert(op.Merge(vertices) == mesh);
    assert(mesh->VerticesCount() == 5);
    assert(mesh->FacesCount() == 6);
    const auto merged = VertexAtPosition(mesh.get(), expected);
    assert(mesh->IsManifold(merged));
    for (const auto edge : mesh->Edges()) {
        assert(!mesh->IsBoundary(edge));
    }
}

/**
 * @brief Checks disconnected fans are atomic failure.
 */
void TestDisconnectedFansAreAtomicFailure() {
    auto mesh = std::make_shared<Mesh>();
    AppendCube(mesh.get(), -3);
    AppendCube(mesh.get(), 3);
    const Vertex vertices[] = {Vertex(0), Vertex(8)};
    const Mesh   before(*mesh);
    OP           op(mesh);
    assert(!op.Merge(vertices));
    assert(mesh->VerticesCount() == before.VerticesCount());
    assert(mesh->EdgesCount() == before.EdgesCount());
    assert(mesh->FacesCount() == before.FacesCount());
}

}

/**
 * @brief Runs the regression cases and reports any violated invariants.
 * @return Zero when the checks complete successfully.
 */
int main() {
    TestNoChange();
    TestAdjacentVerticesOnNgonAndProperties();
    TestConnectedMultiVertexCluster();
    TestTriangleContractionIsAtomicFailure();
    TestNonConsecutivePolygonSelectionIsAtomicFailure();
    TestClosedQuadMesh();
    TestClosedTriangularMesh();
    TestDisconnectedFansAreAtomicFailure();
    return 0;
}
