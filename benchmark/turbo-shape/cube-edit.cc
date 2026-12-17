/**
 * @file cube-edit.cc
 * @brief Regression coverage for cube edit.
 */
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <soup/soup.h>
#include <soup/embedded/shapes.h>
#include <convert/soup.h>
#include <surface/algorithms/subdivision.h>
#include <surface/operator/face/op.h>
#include <surface/operator/face/op-extrude-context.h>

#include <cmath>
#include <iostream>
#include <stdexcept>

using namespace XOS::TS;
using namespace XOS::TS::Surface;

/**
 * @brief Checks the cube.
 * @param mesh Read-only surface mesh.
 * @param vertices Vertex data in traversal order.
 * @param edges Edges participating in the operation.
 * @param faces Faces participating in the operation.
 * @throws std::runtime_error Unexpected mesh counts.
 */
void CheckCube(const Mesh& mesh, size_t vertices, size_t edges, size_t faces) {
    std::cout << "V=" << mesh.VerticesCount() << " E=" << mesh.EdgesCount()
              << " F=" << mesh.FacesCount() << '\n';
    if (mesh.VerticesCount() != vertices || mesh.EdgesCount() != edges ||
        mesh.FacesCount() != faces) {
        throw std::runtime_error("Unexpected mesh counts");
    }

    for (auto v : mesh.Vertices()) {
        if (!mesh.IsManifold(v)) {
            throw std::runtime_error("Non-manifold vertex");
        }
    }

    for (auto e : mesh.Edges()) {
        if (mesh.IsBoundary(e)) {
            throw std::runtime_error("Open edge");
        }
    }

    for (auto f : mesh.Faces()) {
        if (mesh.Valence(f) != 4) {
            throw std::runtime_error("Expected a quad");
        }
    }
}

/**
 * @brief Checks the height.
 * @param mesh Read-only surface mesh.
 * @param face Face to process.
 * @param height Height in model units.
 * @throws std::runtime_error Unexpected top face height.
 */
void CheckHeight(const Mesh& mesh, Face face, float height) {
    for (auto v : mesh.Vertices(face)) {
        const auto z = mesh.GetPosition(v)[2];
        if (!std::isfinite(z) || std::abs(z - height) > 1e-6f) {
            throw std::runtime_error("Unexpected top face height");
        }
    }
}

/**
 * @brief Runs the regression cases and reports any violated invariants.
 * @return Zero when the checks complete successfully.
 * @throws std::runtime_error Invalid cube soup.
 */
int main() {
    Soup cube;
    SoupShapes::Cube(&cube, 2, 2, 2);
    if (!cube.Check()) {
        throw std::runtime_error("Invalid cube soup");
    }
    auto mesh = Convert::SoupConversion::ToMesh(&cube);
    if (!mesh) {
        throw std::runtime_error("Conversion failed");
    }
    CheckCube(*mesh, 8, 12, 6);
    auto       before = mesh->MakeSnapshot();
    const Face top(2);
    {
        auto        session = std::make_shared<FaceOps::OPExtrudeContext>(mesh);
        FaceOps::OP op(mesh, glm::mat4(1));
        if (!op.Extrude(&top, 1, session) || !session->SetOffset(0.5f, true)) {
            throw std::runtime_error("Face extrusion failed");
        }
    }
    CheckCube(*mesh, 12, 20, 10);
    CheckHeight(*mesh, top, 1.5f);
    CatmullClarkSubdivision(*mesh);
    CheckCube(*mesh, 42, 80, 40);
    CheckCube(*before, 8, 12, 6);
    CheckHeight(*before, top, 1.0f);
}
