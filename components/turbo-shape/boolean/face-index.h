/**
 * @file face-index.h
 * @brief Spatial index of planar, oriented regions used during a boolean operation.
 */

#ifndef TS_BOOLEAN_FACE_INDEX_H
#define TS_BOOLEAN_FACE_INDEX_H

#include "boundary.h"
#include "bvh/box-tree.h"
#include "tessellation/planar-projection.h"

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
         * @brief First corner in the contiguous index buffer.
         */
        std::uint32_t first_;

        /**
         * @brief Number of stored elements.
         */
        std::uint32_t count_;

        /**
         * @brief First primitive sharing the same planar outline.
         */
        std::uint32_t parent_;

        /**
         * @brief Original polygon slot before any planar or spatial decomposition.
         */
        std::uint32_t source_;
    };

    /**
     * @brief Initializes the face index from the supplied parameters.
     * @param source Source geometry or buffer.
     * @param tolerance Maximum accepted geometric error.
     */
    FaceIndex(const Boundary& source, double tolerance);

    /**
     * @brief Reads the convex primitive used for clipping and classification.
     * @param face Face to process.
     * @return Computed value.
     */
    [[nodiscard]] std::span<const int> Loop(size_t face) const {
        const auto& f = faces_[face];
        return std::span(indices_).subspan(f.first_, f.count_);
    }

    /**
     * @brief Finds the representative primitive for planar clipping.
     * @param f Face index.
     * @return Parent.
     */
    [[nodiscard]] unsigned Parent(unsigned f) const noexcept {
        return faces_[f].parent_;
    }

    /**
     * @brief Maps a clipping primitive to its original boundary polygon.
     * @param f Primitive index within this index.
     * @return Polygon slot in the input boundary.
     */
    [[nodiscard]] unsigned Source(unsigned f) const noexcept {
        return faces_[f].source_;
    }

    /**
     * @brief Restores the parent perimeter of a decomposed planar face.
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
     * @brief Distinguishes original directed edges from internal clipping diagonals.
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
     * @brief Reports the input vertex domain shared by all clipping primitives.
     * @return Number of addressable original positions.
     */
    [[nodiscard]] size_t PointCount() const noexcept {
        return points_.size();
    }

    /**
     * @brief Looks up an original point in model space.
     * @param id Identifier in the owning collection.
     * @return Borrowed point reference, valid while the underlying storage is unchanged.
     */
    [[nodiscard]] const glm::dvec3& Point(int id) const {
        return points_[id];
    }

    /**
     * @brief Reads the oriented unit normal of a primitive.
     * @param face Face to process.
     * @return Borrowed normal reference, valid while the underlying storage is unchanged.
     */
    [[nodiscard]] const glm::dvec3& Normal(size_t face) const {
        return faces_[face].normal_;
    }

    /**
     * @brief Computes the signed plane distance of a sample.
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
     * @brief Reads the tight bounds of one convex primitive.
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
     * @param source Original input polygon index.
     */
    void Append(std::span<const int> loop, const glm::dvec3& normal, size_t source);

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
     * @brief Original loops keyed by the first primitive of a planar decomposition.
     */
    std::unordered_map<unsigned, std::span<const int>> outlines_;

    /**
     * @brief Acceleration structure shared by overlap and winding queries.
     */
    BoxTree tree_;

    /**
     * @brief Geometric tolerance in model units.
     */
    double tolerance_;
};

}

#endif
