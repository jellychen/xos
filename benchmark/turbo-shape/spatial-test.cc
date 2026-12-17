/**
 * @file spatial-test.cc
 * @brief Exercises independent BVH queries and convex hull degeneracies.
 */

#include <bvh/bvh.h>
#include <bvh/convex-hull.h>

#include <random>
#include <stdexcept>

namespace {
using namespace XOS::TS;

/**
 * @brief Reports a failed invariant in the spatial test.
 * @param valid Flag controlling valid.
 * @throws std::runtime_error Spatial query mismatch.
 */
void Verify(bool valid) {
    if (!valid) {
        throw std::runtime_error("Spatial query mismatch");
    }
}

/**
 * @brief Exercises hull cases in the spatial test.
 */
void HullCases() {
    ConvexHull hull;
    Verify(!hull.Calc());
    hull.AddPoint(2, 0, 0);
    hull.AddPoint(2, 0, 0);
    Verify(hull.Calc() && hull.Vertices().size() == 1);
    hull.AddPoint(-1, 0, 0);
    hull.AddPoint(0, 0, 0);
    Verify(hull.Calc() && hull.Vertices().size() == 2 && hull.Faces().empty());
    hull.AddPoint(2, 1, 0);
    hull.AddPoint(-1, 1, 0);
    Verify(hull.Calc() && hull.Vertices().size() == 4 && hull.Faces().size() == 2);
    hull.Clear();
    for (int i = 0; i != 8; ++i) {
        hull.AddPoint(i & 1, (i >> 1) & 1, (i >> 2) & 1);
    }
    hull.AddPoint(0.5f, 0.5f, 0.5f);
    Verify(hull.Calc() && hull.Faces().size() == 12 && hull.Vertices().size() == 8);
    size_t indices[3];
    Verify(!hull.GetHullFace(12, indices) && !hull.GetHullFace(0, nullptr));
    std::mt19937                    engine(2165);
    std::normal_distribution<float> sample;
    for (int run = 0; run < 64; ++run) {
        hull.Clear();
        std::vector<glm::vec3> points;
        for (int i = 0; i < 128; ++i) {
            points.emplace_back(sample(engine), sample(engine), sample(engine));
            hull.AddPoint(points.back());
        }
        Verify(hull.Calc());
        const auto vertices = hull.Vertices();
        Verify(hull.Faces().size() == 2 * vertices.size() - 4);
        for (auto face : hull.Faces()) {
            const auto a = vertices[face[0]];
            const auto n = glm::normalize(glm::cross(vertices[face[1]] - a, vertices[face[2]] - a));
            for (const auto p : points) {
                Verify(glm::dot(p - a, n) < 1e-5f);
            }
        }
    }
}

/**
 * @brief Exercises query cases in the spatial test.
 */
void QueryCases() {
    Bvh tree;
    tree.BeginBuild();
    glm::vec3 nearest{};
    int       object = -1;
    Verify(!tree.Closest({0, 0, 0}, &nearest, &object));
    for (int i = 0; i < 64; ++i) {
        tree.ConstructVertexCount(i, 3);
        tree.ConstructTriangleCount(i, 1);
        tree.SetVertexXYZ(i, 0, 0, 0, i);
        tree.SetVertexXYZ(i, 1, 1, 0, i);
        tree.SetVertexXYZ(i, 2, 0, 1, i);
        tree.SetTriangleIndices(i, 0, 0, 1, 2);
    }
    tree.Commit();
    for (int i = 0; i < 64; ++i) {
        const glm::vec3 start(0.25f, 0.25f, i + 0.25f);
        Verify(tree.Intersect(Math3D::Ray(start, {0, 0, -1}), &nearest, &object));
        Verify(object == i && nearest == glm::vec3(0.25f, 0.25f, i));
        Verify(tree.Closest({1, 1, start.z}, &nearest, &object));
        Verify(object == i && nearest == glm::vec3(0.5f, 0.5f, i));
        Verify(!tree.Intersect(Math3D::Ray(start, {1, 0, 0})));
    }
    tree.BeginBuild();
    tree.ConstructVertexCount(0, 1);
    tree.ConstructTriangleCount(0, 1);
    tree.SetVertexXYZ(0, 0, 3, 4, 5);
    tree.SetTriangle(0, 0, 0, 0, 0);
    tree.Commit();
    Verify(tree.Closest({0, 0, 0}, &nearest) && nearest == glm::vec3(3, 4, 5));
    Verify(!tree.Intersect(Math3D::Ray({3, 4, 6}, {0, 0, -1})));
}
}

/**
 * @brief Runs the regression cases and reports any violated invariants.
 * @return Zero when the checks complete successfully.
 */
int main() {
    HullCases();
    QueryCases();
}
