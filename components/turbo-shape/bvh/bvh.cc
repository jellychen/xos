/**
 * @file bvh.cc
 * @brief Two-sided ray intersection and closest-point traversal with bounded stack storage.
 */

#include "bvh.h"

#include "ray-triangle.h"

#include "base/math/nearest.h"

#include <stdexcept>

namespace XOS::TS {
namespace {
using Vec = glm::dvec3;

using Math::Nearest::OnTriangle;
using Math::Nearest::Squared;

}

/**
 * @brief Clears previous build state before accepting geometry.
 */
void Bvh::BeginBuild() noexcept {
    ready_ = false;
    objects_.clear();
    primitives_.clear();
}

/**
 * @brief Computes the prepare result for spatial queries.
 * @param index Zero-based element index.
 * @param count Number of entries to process.
 * @return Borrowed prepare reference, valid while the underlying storage is unchanged.
 * @throws std::invalid_argument Negative BVH index or size.
 */
Bvh::Object& Bvh::Prepare(int index, int count) {
    if (index < 0 || count < 0) {
        throw std::invalid_argument("Negative BVH index or size");
    }
    ready_ = false;
    if (static_cast<size_t>(index) >= objects_.size()) {
        objects_.resize(static_cast<size_t>(index) + 1);
    }

    return objects_[index];
}

/**
 * @brief Constructs the vertex count.
 * @param objectIndex Object identifier in the scene.
 * @param verticesCount Number of stored vertices.
 */
void Bvh::ConstructVertexCount(int objectIndex, int verticesCount) {
    Prepare(objectIndex, verticesCount).vertices_.resize(verticesCount);
}

/**
 * @brief Constructs the triangle count.
 * @param objectIndex Object identifier in the scene.
 * @param count Number of entries to process.
 */
void Bvh::ConstructTriangleCount(int objectIndex, int count) {
    Prepare(objectIndex, count).triangles_.resize(count, {-1, -1, -1});
}

/**
 * @brief Updates the vertex XYZ.
 * @param objectIndex Object identifier in the scene.
 * @param vertexIndex Zero-based vertex index within its object.
 * @param x X component.
 * @param y Y component.
 * @param z Z component.
 */
void Bvh::SetVertexXYZ(int objectIndex, int vertexIndex, float x, float y, float z) {
    SetVertex(objectIndex, vertexIndex, glm::vec3(x, y, z));
}

/**
 * @brief Updates the vertex.
 * @param objectIndex Object identifier in the scene.
 * @param vertexIndex Zero-based vertex index within its object.
 * @param position Position in model coordinates.
 * @throws std::invalid_argument Missing BVH vertex.
 */
void Bvh::SetVertex(int objectIndex, int vertexIndex, const float position[3]) {
    if (!position) {
        throw std::invalid_argument("Missing BVH vertex");
    }
    SetVertexXYZ(objectIndex, vertexIndex, position[0], position[1], position[2]);
}

/**
 * @brief Updates the vertex.
 * @param objectIndex Object identifier in the scene.
 * @param vertexIndex Zero-based vertex index within its object.
 * @param position Position in model coordinates.
 * @throws std::invalid_argument Non-finite BVH position.
 */
void Bvh::SetVertex(int objectIndex, int vertexIndex, const glm::vec3& position) {
    if (glm::any(glm::isnan(position)) || glm::any(glm::isinf(position))) {
        throw std::invalid_argument("Non-finite BVH position");
    }
    objects_.at(objectIndex).vertices_.at(vertexIndex) = position;
    ready_                                             = false;
}

/**
 * @brief Updates the triangle.
 * @param objectIndex Object identifier in the scene.
 * @param triangleIndex Zero-based triangle index within its object.
 * @param indices Ordered index buffer.
 * @throws std::invalid_argument Missing triangle indices.
 */
void Bvh::SetTriangle(int objectIndex, int triangleIndex, const int indices[3]) {
    if (!indices) {
        throw std::invalid_argument("Missing triangle indices");
    }
    SetTriangle(objectIndex, triangleIndex, indices[0], indices[1], indices[2]);
}

/**
 * @brief Updates the triangle.
 * @param objectIndex Object identifier in the scene.
 * @param triangleIndex Zero-based triangle index within its object.
 * @param i0 Int used for this operation.
 * @param i1 Int used for this operation.
 * @param i2 Int used for this operation.
 */
void Bvh::SetTriangle(int objectIndex, int triangleIndex, int i0, int i1, int i2) {
    objects_.at(objectIndex).triangles_.at(triangleIndex) = {i0, i1, i2};
    ready_                                                = false;
}

/**
 * @brief Updates the triangle indices.
 * @param objectIndex Object identifier in the scene.
 * @param triangleIndex Zero-based triangle index within its object.
 * @param i0 Int used for this operation.
 * @param i1 Int used for this operation.
 * @param i2 Int used for this operation.
 */
void Bvh::SetTriangleIndices(int objectIndex, int triangleIndex, int i0, int i1, int i2) {
    SetTriangle(objectIndex, triangleIndex, i0, i1, i2);
}

/**
 * @brief Submits the supplied work for execution.
 */
void Bvh::Commit() {
    ready_ = false;
    primitives_.clear();
    size_t count = 0;
    for (const auto& object : objects_) {
        count += object.triangles_.size();
    }
    primitives_.reserve(count);
    std::vector<Detail::Bounds> boxes;
    boxes.reserve(count);
    for (size_t i = 0; i < objects_.size(); ++i) {
        const auto& object = objects_[i];
        for (size_t j = 0; j < object.triangles_.size(); ++j) {
            Detail::Bounds box;
            for (int v : object.triangles_[j]) {
                box.Extend(glm::dvec3(object.vertices_.at(v)));
            }
            boxes.push_back(box);
            primitives_.emplace_back(i, j);
        }
    }
    tree_.Build(boxes);
    ready_ = true;
}

/**
 * @brief Visits candidates that can still improve the current search bound.
 * @param origin Origin in model coordinates.
 * @param direction Direction in model coordinates.
 * @param point Point in model coordinates.
 * @param object Geometry associated with the operation.
 * @return True if the requested operation succeeds.
 */
bool Bvh::Search(const Vec& origin, const Vec* direction, glm::vec3* point, int* object) const {
    if (!ready_) {
        return false;
    }
    double   limit = std::numeric_limits<double>::infinity();
    unsigned best  = std::numeric_limits<unsigned>::max();
    Vec      result{};
    tree_.Search(
        limit,
        [&](const Detail::Bounds& box) {
            return direction ? box.Entry(origin, *direction) : box.DistanceSquared(origin);
        },
        [&](unsigned index) {
            const auto [id, triangle] = primitives_[index];
            const auto& model         = objects_[id];
            const auto& t             = model.triangles_[triangle];
            const Vec a(model.vertices_[t[0]]), b(model.vertices_[t[1]]), c(model.vertices_[t[2]]);
            Vec       candidate;
            double    score;
            if (direction) {
                score = Detail::RayTriangle(origin, *direction, a, b, c);
                if (!std::isfinite(score)) {
                    return;
                }
                candidate = origin + score * *direction;
            } else {
                candidate = OnTriangle(origin, a, b, c);
                score     = Squared(candidate - origin);
            }
            if (score < limit || (score == limit && index < best)) {
                limit  = score;
                best   = index;
                result = candidate;
            }
        });
    if (best >= primitives_.size()) {
        return false;
    }
    if (point) {
        *point = result;
    }
    if (object) {
        *object = primitives_[best].first;
    }

    return true;
}

/**
 * @brief Computes the intersection for the supplied geometry.
 * @param ray Query ray in model coordinates.
 * @param closestPoint Closest point.
 * @param objectIndex Object identifier in the scene.
 * @return True if an intersection was found.
 */
bool Bvh::Intersect(const Math3D::Ray& ray, glm::vec3* closestPoint, int* objectIndex) const {
    const Vec direction(ray.Dir());
    return Search(ray.Origin(), &direction, closestPoint, objectIndex);
}

/**
 * @brief Finds the nearest point on the indexed geometry.
 * @param position Position in model coordinates.
 * @param closestPoint Closest point.
 * @param objectIndex Object identifier in the scene.
 * @return True if a matching element was found.
 */
bool Bvh::Closest(const glm::vec3& position, glm::vec3* closestPoint, int* objectIndex) const {
    return Search(position, nullptr, closestPoint, objectIndex);
}
}
