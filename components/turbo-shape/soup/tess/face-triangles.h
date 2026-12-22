/**
 * @file face-triangles.h
 * @brief Preserves polygon winding and per-face normals across triangle emission.
 */

#ifndef TS_SOUP_TESS_FACE_TRIANGLES_H
#define TS_SOUP_TESS_FACE_TRIANGLES_H

#include "tessellation/ear-clipper.h"

#include <array>
#include <cstdint>
#include <span>
#include <vector>

#include <glm/vec2.hpp>
#include <glm/vec3.hpp>

namespace XOS::TS::Detail {

/**
 * @brief Reuses projection and active ring storage for a sequence of polygon faces.
 */
class FaceTriangles final {
public:

    /**
     * @brief Checks a dominant-axis projection before either triangulation algorithm.
     * @param points Validated input positions.
     * @param loop Polygon with in-range indices, in input order.
     * @param checkBoundary Require a simple projected loop before emitting triangles.
     * @return True for a simple nondegenerate projected polygon.
     */
    [[nodiscard]] bool Prepare(
        std::span<const glm::vec3> points,
        std::span<const uint32_t>  loop,
        bool                       checkBoundary = true);

    /**
     * @brief Stabilizes rounded straight-edge samples after checked polygon clipping.
     * @param points Positions used in the last successful Prepare call.
     * @param triangles Complete projected counterclockwise triples with global vertex ids.
     */
    void Stabilize(std::span<const glm::vec3> points, std::span<std::array<unsigned, 3>> triangles)
        const;

    /**
     * @brief Returns the sign of the last successfully prepared projected perimeter.
     * @return True if a counterclockwise clipping result needs its winding restored.
     */
    [[nodiscard]] bool Clockwise() const noexcept {
        return clockwise_;
    }

    /**
     * @brief Adds the supplied elements after the existing data.
     * @param points Points in model coordinates.
     * @param loop Boundary indices in cyclic order.
     * @param triangles Triangles in input order.
     * @param normals Normals.
     * @param checkBoundary Require a simple projected loop before clipping.
     */
    void Append(
        std::span<const glm::vec3> points,
        std::span<const uint32_t>  loop,
        std::vector<uint32_t>&     triangles,
        std::vector<glm::vec3>&    normals,
        bool                       checkBoundary = true);

private:

    /**
     * @brief Associates a submitted face corner with its chart and output pair.
     */
    struct Corner {
        /**
         * @brief Vertex associated with this record.
         */
        uint32_t vertex_;

        /**
         * @brief Point.
         */
        glm::dvec2 point_;

        /**
         * @brief Exposes projected coordinates without copying the entire ring.
         * @param axis Zero for X, one for Y.
         * @return The corresponding planar coordinate.
         */
        [[nodiscard]] double operator[](int axis) const noexcept {
            return point_[axis];
        }
    };

    /**
     * @brief Indexed ear search for large concave render polygons.
     */
    EarClipper clipper_;

    /**
     * @brief Checks projected boundary simplicity before clipping a nonconvex polygon.
     * @return False for a crossing, touching or backtracking perimeter.
     */
    [[nodiscard]] bool IsSimple() const;

    /**
     * @brief Clips the geometry to the specified domain.
     * @param triangles Triangles in input order.
     * @return True if the requested operation succeeds.
     */
    bool Clip(std::vector<uint32_t>& triangles);

    /**
     * @brief Writes the completed geometry to the output adapter.
     * @param triangles Triangles in input order.
     * @param a First operand.
     * @param b Second operand.
     * @param c Third operand.
     */
    void Emit(std::vector<uint32_t>& triangles, size_t a, size_t b, size_t c) const;

    /**
     * @brief Projected in storage order.
     */
    std::vector<Corner> projected_;

    /**
     * @brief Active in storage order.
     */
    std::vector<size_t> active_;

    /**
     * @brief Area direction for the last valid face, shared by its output triangles.
     */
    glm::vec3 direction_{0};

    /**
     * @brief True when a strictly convex, single-winding fan can be emitted directly.
     */
    bool convex_ = false;

    /**
     * @brief Flag controlling clockwise.
     */
    bool clockwise_ = false;
};

}

#endif
