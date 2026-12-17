/**
 * @file ear-clipper.h
 * @brief Reusable triangulation of projected polygon outlines.
 */

#ifndef TS_TESSELLATION_EAR_CLIPPER_H
#define TS_TESSELLATION_EAR_CLIPPER_H

#include <cstddef>
#include <limits>
#include <span>
#include <vector>

namespace XOS::TS::Detail {

/**
 * @brief Clips ears from an indexed circular list without allocating individual nodes.
 */
class EarClipper final {
public:

    /**
     * @brief Projects the first two components into double precision and clips the contour.
     * @param points A simple polygon in either winding order.
     * @param preserveOrder Keep input winding and abort if clipping would discard a corner.
     * @return Local indices until the next call. By default the triples are counterclockwise.
     */
    template <class Point>
    [[nodiscard]] std::span<const unsigned> Clip(
        const std::vector<Point>& points,
        bool                      preserveOrder = false) {
        triangles_.clear();
        if (points.size() < 3 || points.size() > std::numeric_limits<unsigned>::max()) {
            return {};
        }
        nodes_.resize(points.size());
        for (size_t i = 0; i < points.size(); ++i) {
            nodes_[i] = {static_cast<double>(points[i][0]), static_cast<double>(points[i][1])};
        }
        Run(preserveOrder);
        return triangles_;
    }

private:

    /**
     * @brief Node for polygon tessellation.
     */
    struct Node {
        /**
         * @brief X coordinate.
         */
        double x_;

        /**
         * @brief Y coordinate.
         */
        double y_;

        /**
         * @brief Enclosing edit scope restored on destruction.
         */
        unsigned previous_ = 0;

        /**
         * @brief Next entry in traversal order.
         */
        unsigned next_ = 0;

        /**
         * @brief Flag controlling active.
         */
        bool active_ = true;
    };

    /**
     * @brief Computes the turn result for polygon tessellation.
     * @param a First operand.
     * @param b Second operand.
     * @param c Third operand.
     * @return Computed double.
     */
    static double Turn(const Node& a, const Node& b, const Node& c);

    /**
     * @brief Emits complete ears in a consistent circular traversal.
     * @param preserveOrder Preserve the input boundary even on ambiguous projections.
     */
    void Run(bool preserveOrder);

    /**
     * @brief Tests whether the ear clipper is ear.
     * @param index Zero-based element index.
     * @return True when the ear clipper is ear.
     */
    bool IsEar(unsigned index) const;

    /**
     * @brief Removes the specified entry from the active collection.
     * @param index Zero-based element index.
     */
    void Remove(unsigned index);

    /**
     * @brief Reduces mesh complexity while preserving the active constraints.
     * @param start Initial position or index.
     * @param count Number of entries to process.
     * @return True if the requested operation succeeds.
     */
    bool Simplify(unsigned& start, unsigned& count);

    /**
     * @brief Nodes in storage order.
     */
    std::vector<Node> nodes_;

    /**
     * @brief Order in storage order.
     */
    std::vector<unsigned> order_;

    /**
     * @brief Triangle data in traversal order.
     */
    std::vector<unsigned> triangles_;
};

}

#endif
