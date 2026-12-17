/**
 * @file bvh-split.h
 * @brief Bvh split for geometry primitives.
 */

#ifndef TS_BASE_MATH_SPATIAL_AABB_BVH_SPLIT_H
#define TS_BASE_MATH_SPATIAL_AABB_BVH_SPLIT_H

#include "base/require.h"
#include "bvh.h"

namespace XOS::TS::Math3D::AABB {

/**
 * @brief BVH split for geometry.
 */
class BvhSplit : public Bvh {
public:

    /**
     * @brief Initializes the BVH split from the supplied parameters.
     * @param traversalCost Traversal cost.
     * @param numBins Num bins.
     * @param maxSplitDepth Max split depth.
     * @param minOverlap Min overlap.
     * @param extraRefsBudget Extra refs budget.
     */
    BvhSplit(
        float traversalCost,
        int   numBins,
        int   maxSplitDepth,
        float minOverlap,
        float extraRefsBudget);

    /**
     * @brief Initializes the BVH split with its default state.
     */
    BvhSplit(const BvhSplit&) = delete;

    /**
     * @brief Assigns the supplied state to this instance.
     * @return Reference to the updated instance.
     */
    BvhSplit& operator=(const BvhSplit&) = delete;

    /**
     * @brief Releases the resources held by this BVH split.
     */
    virtual ~BvhSplit() = default;

protected:

    /**
     * @brief Prim ref for geometry.
     */
    struct PrimRef {
        /**
         * @brief Axis-aligned limits of the geometry.
         */
        Box bounds_;

        /**
         * @brief Center.
         */
        glm::vec3 center_;

        /**
         * @brief Stored handle index.
         */
        int idx_ = 0;
    };

    using PrimRefArray = std::vector<PrimRef>;

    /**
     * @brief Selects the split type used for geometry.
     */
    enum class SplitType {
        /**
         * @brief Partition whole objects by centroid.
         */
        OBJECT,

        /**
         * @brief Split the spatial bounds across a plane.
         */
        SPATIAL
    };

    /**
     * @brief Builds the impl.
     * @param bounds Spatial limits in model coordinates.
     * @param numBounds Num bounds.
     */
    virtual void BuildImpl(const Box* bounds, int numBounds) override;

    /**
     * @brief Builds the node.
     * @param req Req.
     * @param primrefs Primrefs.
     */
    void BuildNode(SplitRequest& req, PrimRefArray& primrefs);

    /**
     * @brief Finds the object sah split.
     * @param req Req.
     * @param refs Refs.
     * @return Object sah split.
     */
    SahSplit FindObjectSahSplit(const SplitRequest& req, const PrimRefArray& refs) const;

    /**
     * @brief Finds the spatial sah split.
     * @param req Req.
     * @param refs Refs.
     * @return Spatial sah split.
     */
    SahSplit FindSpatialSahSplit(const SplitRequest& req, const PrimRefArray& refs) const;

    /**
     * @brief Splits the prim refs.
     * @param split Split.
     * @param req Req.
     * @param refs Refs.
     * @param extraRefs Extra refs.
     */
    void SplitPrimRefs(
        const SahSplit&     split,
        const SplitRequest& req,
        PrimRefArray&       refs,
        int&                extraRefs);

    /**
     * @brief Splits the prim ref.
     * @param ref Referenced value.
     * @param axis Axis used for the operation.
     * @param split Split.
     * @param leftref Leftref.
     * @param rightref Rightref.
     * @return True if the requested operation succeeds.
     */
    bool SplitPrimRef(
        const PrimRef& ref,
        int            axis,
        float          split,
        PrimRef&       leftref,
        PrimRef&       rightref) const;

public:

    /**
     * @brief Reports aggregate counts for the current data structure.
     * @param os Destination stream.
     */
    virtual void PrintStatistics(std::ostream& os) const override;

protected:

    /**
     * @brief Allocates the node.
     * @return Borrowed pointer to the allocate node, valid while its owner retains the storage.
     */
    virtual Node* AllocateNode() override;

    /**
     * @brief Initializes the node allocator.
     * @param maxnum Maxnum.
     */
    virtual void InitNodeAllocator(size_t maxnum) override;

private:

    /**
     * @brief Maximum split depth.
     */
    int max_split_depth_ = 0;

    /**
     * @brief Minimum overlap.
     */
    float min_overlap_ = 0;

    /**
     * @brief Extra refs budget.
     */
    float extra_refs_budget_ = 0;

    /**
     * @brief Number of nodes required.
     */
    int num_nodes_required_ = 0;

    /**
     * @brief Number of nodes for regular.
     */
    int num_nodes_for_regular_ = 0;

    /**
     * @brief Number of nodes archived.
     */
    int num_nodes_archived_ = 0;

    /**
     * @brief Node archive in storage order.
     */
    std::list<std::vector<Node>> node_archive_;
};

}

#endif
