/**
 * @file bvh.cc
 * @brief Exposes owned acceleration structures, spatial queries and convex hulls.
 */

#include "modules.h"

#include "base/math/spatial/ray.h"
#include "bvh/bvh.h"
#include "bvh/convex-hull.h"

#include <optional>

namespace XOS::TS::Scripter::Detail {

/**
 * @brief Registers an indexed triangle tree and its closest point and ray queries.
 * @param module Python package receiving the bindings.
 * @param types Native classes registered in the same interpreter.
 * @throws std::exception If the interpreter rejects a binding.
 */
void BindBvh(const Py::Object& module, Types& types) {
    using Tree = std::shared_ptr<Bvh>;
    using Hull = std::shared_ptr<ConvexHull>;
    types.hull_.Property<&ConvexHull::GetHullFacesCount>("face_count")
        .Property<&ConvexHull::GetHullVerticesCount>("vertex_count");
    module
        .Bind(
            "convex_hull",
            [type = types.hull_](const Points& points) {
                auto hull = std::make_shared<ConvexHull>();
                for (const auto& p : points) {
                    hull->AddPoint(Vector(p));
                }
                if (!hull->Calc() || !hull->GetHullFacesCount()) {
                    throw std::runtime_error("a hull with faces could not be constructed");
                }
                return type.Wrap(std::move(hull));
            })
        .Bind(
            "hull_data",
            [](const Hull& hull) {
                Points vertices;
                vertices.reserve(hull->GetHullVerticesCount());
                for (const auto& p : hull->Vertices()) {
                    vertices.push_back({p.x, p.y, p.z});
                }
                const auto faces = hull->Faces();
                return std::pair{std::move(vertices), std::vector(faces.begin(), faces.end())};
            })
        .Bind(
            "build",
            [type = types.tree_](const Points& vertices, const Faces& triangles) {
                CheckPolygons(vertices, triangles);
                auto tree = std::make_shared<Bvh>();
                tree->BeginBuild();
                tree->ConstructVertexCount(0, int(vertices.size()));
                tree->ConstructTriangleCount(0, int(triangles.size()));
                for (size_t i = 0; i < vertices.size(); ++i) {
                    tree->SetVertex(0, int(i), vertices[i].data());
                }
                for (size_t i = 0; i < triangles.size(); ++i) {
                    const auto& face = triangles[i];
                    if (face.size() != 3) {
                        throw std::invalid_argument("BVH requires triangles");
                    }
                    tree->SetTriangle(0, int(i), face[0], face[1], face[2]);
                }
                tree->Commit();
                return type.Wrap(std::move(tree));
            })
        .Bind(
            "closest",
            [](const Tree& tree, const Point& p) -> std::optional<Point> {
                glm::vec3 point;
                if (!tree->Closest(Vector(p), &point)) {
                    return {};
                }
                return Point{point.x, point.y, point.z};
            })
        .Bind(
            "intersect",
            [](const Tree&  tree,
               const Point& origin,
               const Point& direction) -> std::optional<Point> {
                const auto dir = Vector(direction);
                if (dir == glm::vec3(0)) {
                    throw std::invalid_argument("ray direction cannot be zero");
                }
                glm::vec3 point;
                if (!tree->Intersect(Math3D::Ray(Vector(origin), dir), &point)) {
                    return {};
                }
                return Point{point.x, point.y, point.z};
            });
}

}
