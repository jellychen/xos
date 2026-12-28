/**
 * @file intersections.cc
 * @brief Tests the finished triangle soup independently of its construction order.
 */

#include "intersections.h"

#include <algorithm>
#include <array>
#include <vector>

namespace XOS::Font::Test {
namespace {

using Vector   = std::array<double, 3>;
using Triangle = std::array<Vector, 3>;

/**
 * @brief Axis-aligned bounds for one triangle during the X sweep.
 */
struct Box {
    /**
     * @brief Per-axis closed interval endpoints in mesh coordinates.
     */
    Vector low_;
    Vector high_;

    /**
     * @brief Original mesh indices of this triangle.
     */
    std::array<unsigned, 3> face_;
};

/**
 * @brief Form a displacement in three dimensions.
 * @param a Destination point.
 * @param b Source point.
 * @return Directed edge.
 */
Vector Difference(Vector a, Vector b) noexcept {
    return {a[0] - b[0], a[1] - b[1], a[2] - b[2]};
}

/**
 * @brief Form an axis perpendicular to two directions.
 * @param a First vector.
 * @param b Second vector.
 * @return Unnormalized cross product.
 */
Vector Cross(Vector a, Vector b) noexcept {
    return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
}

/**
 * @brief Compute an unnormalized scalar projection.
 * @param a Position vector.
 * @param b Projection axis.
 * @return Signed coordinate on the axis.
 */
double Dot(Vector a, Vector b) noexcept {
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

/**
 * @brief Test for strictly separated projection intervals.
 * @param a First triangle.
 * @param b Second triangle.
 * @param axis Candidate direction, possibly zero for parallel edges.
 * @return True only when there is a gap between the projected triangles.
 */
bool Separated(const Triangle& a, const Triangle& b, Vector axis) noexcept {
    /*
     * Closed intervals count touching as contact and never separate on the zero axis.
     */
    const auto [lowA, highA] = std::minmax({Dot(a[0], axis), Dot(a[1], axis), Dot(a[2], axis)});
    const auto [lowB, highB] = std::minmax({Dot(b[0], axis), Dot(b[1], axis), Dot(b[2], axis)});
    return highA < lowB || highB < lowA;
}

/**
 * @brief Apply the triangle separating axis theorem, including coplanar candidates.
 * @param a First triangle.
 * @param b Second triangle.
 * @return True if no separating axis exists.
 */
bool Intersect(const Triangle& a, const Triangle& b) noexcept {
    /*
     * Test both face normals before considering edge directions.
     */
    const auto normalA = Cross(Difference(a[1], a[0]), Difference(a[2], a[0]));
    const auto normalB = Cross(Difference(b[1], b[0]), Difference(b[2], b[0]));
    if (Separated(a, b, normalA) || Separated(a, b, normalB)) {
        return false;
    }
    for (int i = 0; i < 3; ++i) {
        /*
         * In-plane edge normals handle coplanar triangles. Edge pair products
         * supply the remaining axes for triangles in different planes.
         */
        const auto edgeA = Difference(a[(i + 1) % 3], a[i]);
        const auto edgeB = Difference(b[(i + 1) % 3], b[i]);
        if (Separated(a, b, Cross(edgeA, normalA)) || Separated(a, b, Cross(edgeB, normalB))) {
            return false;
        }
        for (int j = 0; j < 3; ++j) {
            if (Separated(a, b, Cross(edgeA, Difference(b[(j + 1) % 3], b[j])))) {
                return false;
            }
        }
    }
    return true;
}

}

/**
 * @brief Compare every nonincident pair whose closed boxes overlap.
 * @param mesh Fully indexed geometry after all rounding and extrusion.
 * @return True on the first contact or intersection.
 * @throws std::bad_alloc If the sweep cannot allocate bounds.
 * @throws std::length_error If the bounds exceed container capacity.
 */
bool HasIntersection(const Mesh& mesh) {
    /*
     * Build closed boxes once and visit them from left to right.
     */
    const auto&      p = mesh.positions_;
    std::vector<Box> boxes;
    boxes.reserve(mesh.triangles_.size());
    for (const auto& face : mesh.triangles_) {
        Box box{p[face[0]], p[face[0]], face};
        for (int axis = 0; axis < 3; ++axis) {
            box.low_[axis]  = std::min({box.low_[axis], p[face[1]][axis], p[face[2]][axis]});
            box.high_[axis] = std::max({box.high_[axis], p[face[1]][axis], p[face[2]][axis]});
        }
        boxes.push_back(box);
    }
    std::ranges::sort(boxes, {}, &Box::low_);
    for (std::size_t i = 0; i < boxes.size(); ++i) {
        const auto& a = boxes[i];
        for (std::size_t j = i + 1; j < boxes.size() && boxes[j].low_[0] <= a.high_[0]; ++j) {
            /*
             * Adjacent faces have a prescribed contact already checked by vertex links.
             */
            const auto& b = boxes[j];
            if (a.high_[1] < b.low_[1] || b.high_[1] < a.low_[1] || a.high_[2] < b.low_[2] ||
                b.high_[2] < a.low_[2]) {
                continue;
            }
            const auto& [u, v, w] = a.face_;
            const auto& [x, y, z] = b.face_;
            if (u == x || u == y || u == z || v == x || v == y || v == z || w == x || w == y ||
                w == z) {
                continue;
            }
            if (Intersect({p[u], p[v], p[w]}, {p[x], p[y], p[z]})) {
                return true;
            }
        }
    }
    return false;
}

}
