/**
 * @file csg-polygon-builder.cc
 * @brief Builds stable polygon operands without allocating topology objects per edge.
 */

#include "csg-polygon-builder.h"

#include "tessellation/face-bridges.h"

#include <unordered_set>

namespace XOS::TS {

/**
 * @brief Initializes the CSG polygon builder with its default state.
 */
CsgPolygonBuilder::CsgPolygonBuilder() : boundary_(std::make_shared<Detail::Boundary>()) {
}

/**
 * @brief Releases the resources held by this CSG polygon builder.
 */
CsgPolygonBuilder::~CsgPolygonBuilder() = default;

/**
 * @brief Retrieves the edit of the CSG polygon builder.
 * @return Borrowed edit reference, valid while the underlying storage is unchanged.
 */
Detail::Boundary& CsgPolygonBuilder::Edit() {
    if (boundary_.use_count() > 1) {
        boundary_ = std::make_shared<Detail::Boundary>(*boundary_);
    }

    return *boundary_;
}

/**
 * @brief Reserves capacity for subsequent insertions.
 * @param points Points in model coordinates.
 * @param corners Polygon corners in boundary order.
 * @param faces Faces participating in the operation.
 */
void CsgPolygonBuilder::Reserve(size_t points, size_t corners, size_t faces) {
    auto& data = Edit();
    data.points_.reserve(points);
    data.corners_.reserve(corners);
    data.offsets_.reserve(faces + 1);
}

/**
 * @brief Appends a vertex at the supplied position.
 * @param x X component.
 * @param y Y component.
 * @param z Z component.
 * @return Index assigned to the new element.
 * @throws std::invalid_argument Non-finite solid vertex.
 * @throws std::length_error Too many solid vertices.
 */
int CsgPolygonBuilder::AddVertex(float x, float y, float z) {
    if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(z)) {
        throw std::invalid_argument("Non-finite solid vertex");
    }
    auto& points = Edit().points_;
    if (points.size() >= std::numeric_limits<int>::max()) {
        throw std::length_error("Too many solid vertices");
    }
    points.emplace_back(x, y, z);
    return static_cast<int>(points.size() - 1);
}

/**
 * @brief Appends a vertex at the supplied position.
 * @param position Position in model coordinates.
 * @return Index assigned to the new element.
 * @throws std::invalid_argument Missing vertex coordinates.
 */
int CsgPolygonBuilder::AddVertex(const float position[3]) {
    if (!position) {
        throw std::invalid_argument("Missing vertex coordinates");
    }

    return AddVertex(position[0], position[1], position[2]);
}

/**
 * @brief Appends a vertex at the supplied position.
 * @param v Vector in the active coordinate frame.
 * @return Index assigned to the new element.
 */
int CsgPolygonBuilder::AddVertex(const glm::vec3& v) {
    return AddVertex(v.x, v.y, v.z);
}

/**
 * @brief Appends a polygon with the supplied corner order.
 * @param indices Ordered index buffer.
 * @throws std::invalid_argument A face requires at least three corners.
 * @throws std::out_of_range Face references a missing solid vertex.
 */
void CsgPolygonBuilder::AddFace(std::span<const int> indices) {
    if (indices.size() < 3) {
        throw std::invalid_argument("A face requires at least three corners");
    }

    for (int id : indices) {
        if (id < 0 || static_cast<size_t>(id) >= boundary_->points_.size()) {
            throw std::out_of_range("Face references a missing solid vertex");
        }
    }
    auto&      data     = Edit();
    auto       start    = data.corners_.size();
    const auto previous = data.offsets_.size();
    try {
        if (indices.size() <= 3 ||
            std::unordered_set<int>(indices.begin(), indices.end()).size() == indices.size()) {
            data.corners_.insert(data.corners_.end(), indices.begin(), indices.end());
            data.CloseLoop();
            return;
        }
        Detail::Contour ring(indices.begin(), indices.end());
        if (ring.front() == ring.back()) {
            ring.pop_back();
        }
        glm::dvec3 normal(0);
        const auto origin = data.points_[ring.front()];
        for (size_t i = 2; i < ring.size(); ++i) {
            normal +=
                glm::cross(data.points_[ring[i - 1]] - origin, data.points_[ring[i]] - origin);
        }
        if (glm::dot(normal, normal) == 0) {
            throw std::invalid_argument("Degenerate support loop");
        }

        for (const auto& part : Detail::SplitBridges(data.points_, std::move(ring), {}, normal)) {
            data.corners_.insert(data.corners_.end(), part.begin(), part.end());
            data.CloseLoop();
        }
    } catch (...) {
        data.corners_.resize(start);
        data.offsets_.resize(previous);
        throw;
    }
}

/**
 * @brief Appends a polygon with the supplied corner order.
 * @param indices Ordered index buffer.
 */
void CsgPolygonBuilder::AddFace(const std::vector<int>& indices) {
    AddFace(std::span(indices));
}

/**
 * @brief Appends a polygon with the supplied corner order.
 * @param a First operand.
 * @param b Second operand.
 * @param c Third operand.
 */
void CsgPolygonBuilder::AddFace(int a, int b, int c) {
    AddFace(std::array{a, b, c});
}

/**
 * @brief Appends a polygon with the supplied corner order.
 * @param a First operand.
 * @param b Second operand.
 * @param c Third operand.
 * @param d Distance or scalar coefficient.
 */
void CsgPolygonBuilder::AddFace(int a, int b, int c, int d) {
    AddFace(std::array{a, b, c, d});
}

/**
 * @brief Appends a polygon with the supplied corner order.
 * @param indices Ordered index buffer.
 * @param count Number of entries to process.
 */
void CsgPolygonBuilder::AddFace(const uint32_t* indices, size_t count) {
    if (!indices || count < 3) {
        return;
    }
    static_assert(std::is_same_v<std::make_signed_t<uint32_t>, int>);
    AddFace(std::span(reinterpret_cast<const int*>(indices), count));
}

/**
 * @brief Builds the raw.
 * @return Borrowed pointer to the raw, valid while its owner retains the storage.
 */
CsgPolygon* CsgPolygonBuilder::BuildRaw() {
    auto polygon       = std::make_unique<CsgPolygon>();
    polygon->boundary_ = boundary_;
    return polygon.release();
}

/**
 * @brief Builds the CSG polygon builder from the current inputs.
 * @return Shared result, or null when the input cannot be converted.
 */
std::shared_ptr<CsgPolygon> CsgPolygonBuilder::Build() {
    auto polygon       = std::make_shared<CsgPolygon>();
    polygon->boundary_ = boundary_;
    return polygon;
}
}
