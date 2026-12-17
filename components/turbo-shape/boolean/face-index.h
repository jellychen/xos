/**
 * @file face-index.h
 * @brief Spatial index of planar, oriented regions used during a boolean operation.
 */

#ifndef TS_BOOLEAN_FACE_INDEX_H
#define TS_BOOLEAN_FACE_INDEX_H

#include "boundary.h"
#include "bvh/box-tree.h"

#include <array>
#include <unordered_map>

namespace XOS::TS::Detail {

/**
 * @brief Retains convex input loops and splits concave or nonplanar faces for clipping.
 */
class FaceIndex final {
public:

    /**
     * @brief Identifies a polygon in a surface mesh.
     */
    struct Face {
        /**
         * @brief Normal direction in model space.
         */
        glm::dvec3 normal_;

        /**
         * @brief First.
         */
        std::uint32_t first_;

        /**
         * @brief Number of stored elements.
         */
        std::uint32_t count_;

        /**
         * @brief Parent.
         */
        std::uint32_t parent_;
    };

    /**
     * @brief Initializes the face index from the supplied parameters.
     * @param source Source geometry or buffer.
     * @param tolerance Maximum accepted geometric error.
     */
    FaceIndex(const Boundary& source, double tolerance);

    /**
     * @brief Computes the loop result for boundary representation booleans.
     * @param face Face to process.
     * @return Computed value.
     */
    [[nodiscard]] std::span<const int> Loop(size_t face) const {
        const auto& f = faces_[face];
        return std::span(indices_).subspan(f.first_, f.count_);
    }

    /**
     * @brief Computes the parent position in the heap.
     * @param f Face index.
     * @return Parent.
     */
    [[nodiscard]] unsigned Parent(unsigned f) const noexcept {
        return faces_[f].parent_;
    }

    /**
     * @brief Computes the outline result for boundary representation booleans.
     * @param f Face index.
     * @return Outline.
     */
    [[nodiscard]] std::span<const int> Outline(unsigned f) const {
        if (!outlines_.empty()) {
            const auto it = outlines_.find(Parent(f));
            if (it != outlines_.end()) {
                return it->second;
            }
        }

        return Loop(f);
    }

    /**
     * @brief Computes the boundary edge result for boundary representation booleans.
     * @param f Face index.
     * @param a First operand.
     * @param b Second operand.
     * @return True if the requested operation succeeds.
     */
    [[nodiscard]] bool BoundaryEdge(unsigned f, int a, int b) const {
        if (outlines_.empty()) {
            return true;
        }
        const auto outline  = Outline(f);
        int        previous = outline.back();
        for (auto id : outline) {
            if (previous == a && id == b) {
                return true;
            }
            previous = id;
        }

        return false;
    }

    /**
     * @brief Computes the point result for boundary representation booleans.
     * @param id Identifier in the owning collection.
     * @return Borrowed point reference, valid while the underlying storage is unchanged.
     */
    [[nodiscard]] const glm::dvec3& Point(int id) const {
        return points_[id];
    }

    /**
     * @brief Computes the normal result for boundary representation booleans.
     * @param face Face to process.
     * @return Borrowed normal reference, valid while the underlying storage is unchanged.
     */
    [[nodiscard]] const glm::dvec3& Normal(size_t face) const {
        return faces_[face].normal_;
    }

    /**
     * @brief Computes the Euclidean distance in model coordinates.
     * @param face Face to process.
     * @param sample Sample index.
     * @return Euclidean distance in model units.
     */
    [[nodiscard]] double Distance(size_t face, const glm::dvec3& sample) const {
        return glm::dot(Normal(face), sample - Point(Loop(face).front()));
    }

    /**
     * @brief Finds the element containing the query position.
     * @param face Face to process.
     * @param sample Sample index.
     * @return Locate.
     */
    [[nodiscard]] int Locate(size_t face, const glm::dvec3& sample) const;

    /**
     * @brief Determines the location of the sample relative to the boundary.
     * @param sample Sample index.
     * @param normal Normal direction in model space.
     * @return Classify.
     */
    [[nodiscard]] int Classify(const glm::dvec3& sample, const glm::dvec3& normal) const;

    /**
     * @brief Retrieves the tree of the face index.
     * @return Borrowed tree reference, valid while the underlying storage is unchanged.
     */
    [[nodiscard]] const BoxTree& Tree() const noexcept {
        return tree_;
    }

    /**
     * @brief Reports the number of stored elements.
     * @return Number of stored elements.
     */
    [[nodiscard]] size_t Count() const noexcept {
        return faces_.size();
    }

    /**
     * @brief Computes the box result for boundary representation booleans.
     * @param face Face to process.
     * @return Borrowed box reference, valid while the underlying storage is unchanged.
     */
    [[nodiscard]] const Bounds& Box(size_t face) const {
        return boxes_[face];
    }

    /**
     * @brief Retrieves the tolerance of the face index.
     * @return Tolerance.
     */
    [[nodiscard]] double Tolerance() const noexcept {
        return tolerance_;
    }

private:

    /**
     * @brief Adds the supplied elements after the existing data.
     * @param loop Boundary indices in cyclic order.
     * @param normal Normal direction in model space.
     */
    void Append(std::span<const int> loop, const glm::dvec3& normal);

    /**
     * @brief Point coordinates in model space.
     */
    std::span<const glm::dvec3> points_;

    /**
     * @brief Indices into the associated vertex or element storage.
     */
    std::vector<int> indices_;

    /**
     * @brief Polygon data in face order.
     */
    std::vector<Face> faces_;

    /**
     * @brief Boxes in storage order.
     */
    std::vector<Bounds> boxes_;

    /**
     * @brief Outlines.
     */
    std::unordered_map<unsigned, std::span<const int>> outlines_;

    /**
     * @brief Tree.
     */
    BoxTree tree_;

    /**
     * @brief Tolerance.
     */
    double tolerance_;
};

using Projected = std::array<double, 2>;

/**
 * @brief Computes the projection axis result for boundary representation booleans.
 * @param normal Normal direction in model space.
 * @return Projection axis.
 */
[[nodiscard]] int ProjectionAxis(const glm::dvec3& normal);

/**
 * @brief Projects a position into the selected two-dimensional basis.
 * @param point Point in model coordinates.
 * @param axis Axis used for the operation.
 * @return Project2D.
 */
[[nodiscard]] Projected Project2D(const glm::dvec3& point, int axis);

}

#endif
