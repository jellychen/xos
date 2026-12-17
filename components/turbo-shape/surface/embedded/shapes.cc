/**
 * @file shapes.cc
 * @brief Shapes for halfedge mesh.
 */

#include "shapes.h"

#include "surface/algorithms/misc.h"
#include "surface/algorithms/subdivision.h"

namespace XOS::TS::Surface {

namespace {

/**
 * @brief Projects the to unit sphere.
 * @param mesh Surface mesh whose connectivity and properties participate in the operation.
 */
void ProjectToUnitSphere(Mesh& mesh) {
    for (auto v : mesh.Vertices()) {
        auto p = mesh.GetPosition(v);
        auto n = Norm(p);
        mesh.SetPosition(v, (1.0 / n) * p);
    }
}

}

/**
 * @brief Retrieves the tetrahedron of the shapes.
 * @return Shared ownership of the resulting mesh.
 */
std::shared_ptr<Mesh> Shapes::Tetrahedron() {
    auto  mesh = std::make_shared<Mesh>();
    float a    = 1.0f / 3.0f;
    float b    = sqrt(8.0f / 9.0f);
    float c    = sqrt(2.0f / 9.0f);
    float d    = sqrt(2.0f / 3.0f);
    auto  v0   = mesh->AddVertex(Point(0, 0, 1));
    auto  v1   = mesh->AddVertex(Point(-c, d, -a));
    auto  v2   = mesh->AddVertex(Point(-c, -d, -a));
    auto  v3   = mesh->AddVertex(Point(b, 0, -a));
    mesh->AddTriangle(v0, v1, v2);
    mesh->AddTriangle(v0, v2, v3);
    mesh->AddTriangle(v0, v3, v1);
    mesh->AddTriangle(v3, v2, v1);
    return mesh;
}

/**
 * @brief Retrieves the hexahedron of the shapes.
 * @return Shared ownership of the resulting mesh.
 */
std::shared_ptr<Mesh> Shapes::Hexahedron() {
    auto  mesh = std::make_shared<Mesh>();
    float a    = 1.0f / sqrt(3.0f);
    auto  v0   = mesh->AddVertex(Point(-a, -a, -a));
    auto  v1   = mesh->AddVertex(Point(a, -a, -a));
    auto  v2   = mesh->AddVertex(Point(a, a, -a));
    auto  v3   = mesh->AddVertex(Point(-a, a, -a));
    auto  v4   = mesh->AddVertex(Point(-a, -a, a));
    auto  v5   = mesh->AddVertex(Point(a, -a, a));
    auto  v6   = mesh->AddVertex(Point(a, a, a));
    auto  v7   = mesh->AddVertex(Point(-a, a, a));
    mesh->AddQuad(v3, v2, v1, v0);
    mesh->AddQuad(v2, v6, v5, v1);
    mesh->AddQuad(v5, v6, v7, v4);
    mesh->AddQuad(v0, v4, v7, v3);
    mesh->AddQuad(v3, v7, v6, v2);
    mesh->AddQuad(v1, v5, v4, v0);
    return mesh;
}

/**
 * @brief Retrieves the octahedron of the shapes.
 * @return Shared ownership of the resulting mesh.
 */
std::shared_ptr<Mesh> Shapes::Octahedron() {
    auto mesh = Hexahedron();
    Dual(*(mesh.get()));
    ProjectToUnitSphere(*(mesh.get()));
    return mesh;
}

/**
 * @brief Retrieves the dodecahedron of the shapes.
 * @return Shared ownership of the resulting mesh.
 */
std::shared_ptr<Mesh> Shapes::Dodecahedron() {
    auto mesh = Icosahedron();
    Dual(*(mesh.get()));
    ProjectToUnitSphere(*(mesh.get()));
    return mesh;
}

/**
 * @brief Retrieves the icosahedron of the shapes.
 * @return Shared ownership of the resulting mesh.
 */
std::shared_ptr<Mesh> Shapes::Icosahedron() {
    auto mesh = std::make_shared<Mesh>();

    /*
     * Golden ratio.
     */
    float phi = (1.0f + sqrt(5.0f)) * 0.5f;
    float a   = 1.0f;
    float b   = 1.0f / phi;

    auto v1  = mesh->AddVertex(Point(0, b, -a));
    auto v2  = mesh->AddVertex(Point(b, a, 0));
    auto v3  = mesh->AddVertex(Point(-b, a, 0));
    auto v4  = mesh->AddVertex(Point(0, b, a));
    auto v5  = mesh->AddVertex(Point(0, -b, a));
    auto v6  = mesh->AddVertex(Point(-a, 0, b));
    auto v7  = mesh->AddVertex(Point(0, -b, -a));
    auto v8  = mesh->AddVertex(Point(a, 0, -b));
    auto v9  = mesh->AddVertex(Point(a, 0, b));
    auto v10 = mesh->AddVertex(Point(-a, 0, -b));
    auto v11 = mesh->AddVertex(Point(b, -a, 0));
    auto v12 = mesh->AddVertex(Point(-b, -a, 0));

    ProjectToUnitSphere(*(mesh.get()));

    mesh->AddTriangle(v3, v2, v1);
    mesh->AddTriangle(v2, v3, v4);
    mesh->AddTriangle(v6, v5, v4);
    mesh->AddTriangle(v5, v9, v4);
    mesh->AddTriangle(v8, v7, v1);
    mesh->AddTriangle(v7, v10, v1);
    mesh->AddTriangle(v12, v11, v5);
    mesh->AddTriangle(v11, v12, v7);
    mesh->AddTriangle(v10, v6, v3);
    mesh->AddTriangle(v6, v10, v12);
    mesh->AddTriangle(v9, v8, v2);
    mesh->AddTriangle(v8, v9, v11);
    mesh->AddTriangle(v3, v6, v4);
    mesh->AddTriangle(v9, v2, v4);
    mesh->AddTriangle(v10, v3, v1);
    mesh->AddTriangle(v2, v8, v1);
    mesh->AddTriangle(v12, v10, v7);
    mesh->AddTriangle(v8, v11, v7);
    mesh->AddTriangle(v6, v12, v5);
    mesh->AddTriangle(v11, v9, v5);

    return mesh;
}

/**
 * @brief Generates the quad sphere geometry.
 * @param nSubdivisions Number of refinement levels.
 * @return Shared ownership of the resulting mesh.
 */
std::shared_ptr<Mesh> Shapes::QuadSphere(size_t nSubdivisions) {
    auto mesh = Hexahedron();
    for (size_t i = 0; i < nSubdivisions; i++) {
        CatmullClarkSubdivision(*(mesh.get()));
        ProjectToUnitSphere(*(mesh.get()));
    }

    return mesh;
}

/**
 * @brief Generates the UVsphere geometry.
 * @param center Center in model coordinates.
 * @param radius Radius in model units.
 * @param nSlices Number of angular intervals.
 * @param nStacks Number of intervals along the polar direction.
 * @return Shared ownership of the resulting mesh.
 */
std::shared_ptr<Mesh>
Shapes::UVSphere(const Point& center, Scalar radius, size_t nSlices, size_t nStacks) {
    auto mesh = std::make_shared<Mesh>();

    /*
     * Add top vertex.
     */
    auto v0 = mesh->AddVertex(Point(center[0], center[2], center[1] + radius));

    /*
     * Generate vertices per stack / slice.
     */
    for (size_t i = 0; i < nStacks - 1; i++) {
        auto phi = M_PI * double(i + 1) / double(nStacks);
        for (size_t j = 0; j < nSlices; ++j) {
            auto theta = 2.0 * M_PI * double(j) / double(nSlices);
            auto x     = center[0] + radius * std::sin(phi) * std::cos(theta);
            auto z     = center[1] + radius * std::cos(phi);
            auto y     = center[2] + radius * std::sin(phi) * std::sin(theta);
            mesh->AddVertex(Point(x, y, z));
        }
    }

    /*
     * Add bottom vertex.
     */
    auto v1 = mesh->AddVertex(Point(center[0], center[2], center[1] - radius));

    /*
     * Add top / bottom triangles.
     */
    size_t i0, i1;
    for (size_t i = 0; i < nSlices; ++i) {
        i0 = i + 1;
        i1 = (i + 1) % nSlices + 1;
        mesh->AddTriangle(v0, Vertex(i0), Vertex(i1));

        i0 = i + nSlices * (nStacks - 2) + 1;
        i1 = (i + 1) % nSlices + nSlices * (nStacks - 2) + 1;
        mesh->AddTriangle(v1, Vertex(i1), Vertex(i0));
    }

    /*
     * Add quads per stack / slice.
     */
    size_t i2, i3;
    for (size_t j = 0; j < nStacks - 2; ++j) {
        size_t idx0 = j * nSlices + 1;
        size_t idx1 = (j + 1) * nSlices + 1;
        for (size_t i = 0; i < nSlices; ++i) {
            i0 = idx0 + i;
            i1 = idx0 + (i + 1) % nSlices;
            i2 = idx1 + (i + 1) % nSlices;
            i3 = idx1 + i;
            mesh->AddQuad(Vertex(i3), Vertex(i2), Vertex(i1), Vertex(i0));
        }
    }

    return mesh;
}

/**
 * @brief Generates the plane geometry.
 * @param size Number of elements.
 * @param resolution Grid resolution.
 * @return Shared ownership of the resulting mesh.
 */
std::shared_ptr<Mesh> Shapes::Plane(float size, size_t resolution) {
    assert(resolution >= 1);
    auto mesh = std::make_shared<Mesh>();

    float halfSize = size / 2.0f;

    /*
     * Generate vertices.
     */
    Point p(-halfSize, -halfSize, 0);
    for (size_t i = 0; i < resolution + 1; i++) {
        for (size_t j = 0; j < resolution + 1; j++) {
            mesh->AddVertex(p);
            p[1] += size / resolution;
        }
        p[1] = -halfSize;
        p[0] += size / resolution;
    }

    /*
     * Generate faces.
     */
    for (size_t i = 0; i < resolution; i++) {
        for (size_t j = 0; j < resolution; j++) {
            auto v0 = Vertex(j + i * (resolution + 1));
            auto v1 = Vertex(v0.Index() + resolution + 1);
            auto v2 = Vertex(v0.Index() + resolution + 2);
            auto v3 = Vertex(v0.Index() + 1);
            mesh->AddQuad(v0, v1, v2, v3);
        }
    }

    return mesh;
}

/**
 * @brief Generates the cone geometry.
 * @param nSubdivisions Number of refinement levels.
 * @param radius Radius in model units.
 * @param height Height in model units.
 * @return Shared ownership of the resulting mesh.
 */
std::shared_ptr<Mesh> Shapes::Cone(size_t nSubdivisions, Scalar radius, Scalar height) {
    assert(nSubdivisions >= 3);
    auto mesh = std::make_shared<Mesh>();

    /*
     * Add vertices subdividing a circle.
     */
    std::vector<Vertex> baseVertices;
    for (size_t i = 0; i < nSubdivisions; i++) {
        Scalar ratio = static_cast<Scalar>(i) / (nSubdivisions);
        Scalar r     = ratio * (M_PI * 2.0);
        Scalar x     = std::cos(r) * radius;
        Scalar y     = std::sin(r) * radius;
        auto   v     = mesh->AddVertex(Point(x, y, 0.0));
        baseVertices.push_back(v);
    }

    /*
     * Add the tip of the cone.
     */
    auto v0 = mesh->AddVertex(Point(0.0, 0.0, height));

    /*
     * Generate triangular faces.
     */
    for (size_t i = 0; i < nSubdivisions; i++) {
        auto ii = (i + 1) % nSubdivisions;
        mesh->AddTriangle(v0, Vertex(i), Vertex(ii));
    }

    /*
     * Reverse order for consistent face orientation.
     */
    std::reverse(baseVertices.begin(), baseVertices.end());

    /*
     * Add polygonal base face.
     */
    mesh->AddFace(baseVertices);
    return mesh;
}

/**
 * @brief Generates the cylinder geometry.
 * @param nSubdivisions Number of refinement levels.
 * @param radius Radius in model units.
 * @param height Height in model units.
 * @return Shared ownership of the resulting mesh.
 */
std::shared_ptr<Mesh> Shapes::Cylinder(size_t nSubdivisions, Scalar radius, Scalar height) {
    assert(nSubdivisions >= 3);
    auto mesh = std::make_shared<Mesh>();

    /*
     * Generate vertices.
     */
    std::vector<Vertex> bottomVertices;
    std::vector<Vertex> topVertices;
    for (size_t i = 0; i < nSubdivisions; i++) {
        Scalar ratio = static_cast<Scalar>(i) / (nSubdivisions);
        Scalar r     = ratio * (M_PI * 2.0);
        Scalar x     = std::cos(r) * radius;
        Scalar y     = std::sin(r) * radius;
        Vertex v     = mesh->AddVertex(Point(x, y, 0.0));
        bottomVertices.push_back(v);
        v = mesh->AddVertex(Point(x, y, height));
        topVertices.push_back(v);
    }

    /*
     * Add faces around the cylinder.
     */
    for (size_t i = 0; i < nSubdivisions; i++) {
        auto ii = i * 2;
        auto jj = (ii + 2) % (nSubdivisions * 2);
        auto kk = (ii + 3) % (nSubdivisions * 2);
        auto ll = ii + 1;
        mesh->AddQuad(Vertex(ii), Vertex(jj), Vertex(kk), Vertex(ll));
    }

    /*
     * Add top polygon.
     */
    mesh->AddFace(topVertices);

    /*
     * Reverse order for consistent face orientation.
     */
    std::reverse(bottomVertices.begin(), bottomVertices.end());

    /*
     * Add bottom polygon.
     */
    mesh->AddFace(bottomVertices);
    return mesh;
}

/**
 * @brief Generates the torus geometry.
 * @param radialResolution Radial resolution.
 * @param tubularResolution Tubular resolution.
 * @param radius Radius in model units.
 * @param thickness Thickness.
 * @return Shared result, or null when the input cannot be converted.
 */
std::shared_ptr<Mesh>
Shapes::Torus(size_t radialResolution, size_t tubularResolution, Scalar radius, Scalar thickness) {
    assert(radialResolution >= 3);
    assert(tubularResolution >= 3);
    auto mesh = std::make_shared<Mesh>();

    /*
     * Generate vertices.
     */
    for (size_t i = 0; i < radialResolution; i++) {
        for (size_t j = 0; j < tubularResolution; j++) {
            Scalar u = static_cast<Scalar>(j) / tubularResolution * M_PI * 2.0;
            Scalar v = static_cast<Scalar>(i) / radialResolution * M_PI * 2.0;
            Scalar x = (radius + thickness * std::cos(v)) * std::cos(u);
            Scalar y = (radius + thickness * std::cos(v)) * std::sin(u);
            Scalar z = thickness * std::sin(v);
            mesh->AddVertex(Point(x, y, z));
        }
    }

    /*
     * Add quad faces.
     */
    for (size_t i = 0; i < radialResolution; i++) {
        auto iNext = (i + 1) % radialResolution;
        for (size_t j = 0; j < tubularResolution; j++) {
            auto jNext = (j + 1) % tubularResolution;
            auto i0    = i * tubularResolution + j;
            auto i1    = i * tubularResolution + jNext;
            auto i2    = iNext * tubularResolution + jNext;
            auto i3    = iNext * tubularResolution + j;
            mesh->AddQuad(Vertex(i0), Vertex(i1), Vertex(i2), Vertex(i3));
        }
    }

    return mesh;
}

}
