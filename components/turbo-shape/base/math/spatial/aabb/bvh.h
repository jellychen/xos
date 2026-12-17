/**
 * @file bvh.h
 * @brief Bvh for geometry primitives.
 */

#ifndef TS_BASE_MATH_SPATIAL_AABB_BVH_H
#define TS_BASE_MATH_SPATIAL_AABB_BVH_H

#include "base/require.h"
#include "box.h"
#include "sah-split.h"
#include "split-request.h"

namespace XOS::TS::Math3D::AABB {

/**
 * @brief BVH for geometry.
 */
class Bvh {
public:

    /**
     * @brief Initializes the BVH from the supplied parameters.
     * @param traversalCost Traversal cost.
     * @param numBins Num bins.
     * @param usesah Whether to usesah.
     */
    Bvh(float traversalCost, int numBins = 64, bool usesah = false);

    /**
     * @brief Releases the resources held by this BVH.
     */
    virtual ~Bvh() = default;

    /**
     * @brief Selects the node type used for geometry.
     */
    enum NodeType {
        /**
         * @brief Branch with child nodes.
         */
        INTERNAL,

        /**
         * @brief Terminal node containing primitive references.
         */
        LEAF
    };

    /**
     * @brief Node for geometry.
     */
    struct Node {
        /**
         * @brief Type.
         */
        NodeType type_ = INTERNAL;

        /**
         * @brief Axis-aligned limits of the geometry.
         */
        Box bounds_;

        /**
         * @brief Zero-based element index.
         */
        int index_ = 0;

        /**
         * @brief Left child for a branch or the first primitive index for a leaf.
         */
        union {
            /**
             * @brief Pointer to the lc.
             */
            Node* lc_ = nullptr;

            /**
             * @brief Startidx.
             */
            int startidx_;
        };

        /**
         * @brief Right child for a branch or the final primitive index for a leaf.
         */
        union {
            /**
             * @brief Pointer to the rc.
             */
            Node* rc_ = nullptr;

            /**
             * @brief Numprims.
             */
            int numprims_;
        };
    };

    /**
     * @brief Computes the axis-aligned extent of the supplied positions.
     * @return Borrowed bounds reference, valid while the underlying storage is unchanged.
     */
    const Box& Bounds() const;

    /**
     * @brief Builds the BVH from the current inputs.
     * @param bounds Spatial limits in model coordinates.
     * @param numBounds Num bounds.
     */
    void Build(const Box* bounds, int numBounds);

    /**
     * @brief Retrieves the height.
     * @return Height.
     */
    int GetHeight() const;

    /**
     * @brief Retrieves the indices.
     * @return Borrowed pointer to the indices, valid while its owner retains the storage.
     */
    virtual const int* GetIndices() const;

    /**
     * @brief Retrieves the indices count.
     * @return Number of get indices in the active range.
     */
    virtual size_t GetIndicesCount() const;

    /**
     * @brief Retrieves the root of the BVH.
     * @return Borrowed pointer to the root, valid while its owner retains the storage.
     */
    const Node* Root() const;

    /**
     * @brief Retrieves the node count.
     * @return Number of get node in the active range.
     */
    size_t GetNodeCount() const;

    /**
     * @brief Reports aggregate counts for the current data structure.
     * @param os Destination stream.
     */
    virtual void PrintStatistics(std::ostream& os) const;

protected:

    /**
     * @brief Builds the impl.
     * @param bounds Spatial limits in model coordinates.
     * @param numBounds Num bounds.
     */
    virtual void BuildImpl(const Box* bounds, int numBounds);

    /**
     * @brief Allocates the node.
     * @return Borrowed pointer to the allocate node, valid while its owner retains the storage.
     */
    virtual Node* AllocateNode();

    /**
     * @brief Initializes the node allocator.
     * @param maxnum Maxnum.
     */
    virtual void InitNodeAllocator(size_t maxnum);

    using SplitRequest = Detail::BvhSplitRequest<Node>;

    using SahSplit = Detail::BvhSahSplit;

    /**
     * @brief Builds the node.
     * @param req Req.
     * @param bounds Spatial limits in model coordinates.
     * @param centroids Centroids.
     * @param primindices Primindices.
     */
    void BuildNode(
        const SplitRequest& req,
        const Box*          bounds,
        const glm::vec3*    centroids,
        int*                primindices);

    /**
     * @brief Finds the sah split.
     * @param req Req.
     * @param bounds Spatial limits in model coordinates.
     * @param centroids Centroids.
     * @param primindices Primindices.
     * @return Sah split.
     */
    SahSplit FindSahSplit(
        const SplitRequest& req,
        const Box*          bounds,
        const glm::vec3*    centroids,
        int*                primindices) const;

    /**
     * @brief Nodes in storage order.
     */
    std::vector<Node> nodes_;

    /**
     * @brief Indices into the associated vertex or element storage.
     */
    std::vector<int> indices_;

    /**
     * @brief Nodecnt.
     */
    int nodecnt_;

    /**
     * @brief Packed indices in storage order.
     */
    std::vector<int> packed_indices_;

    /**
     * @brief Axis-aligned limits of the geometry.
     */
    Box bounds_;

    /**
     * @brief Pointer to the root.
     */
    Node* root_ = nullptr;

    /**
     * @brief Flag controlling usesah.
     */
    bool usesah_ = false;

    /**
     * @brief Vertical extent.
     */
    int height_ = 0;

    /**
     * @brief Traversal cost.
     */
    float traversal_cost_ = 0;

    /**
     * @brief Number of bins.
     */
    int num_bins_ = 0;
};

}

#endif
