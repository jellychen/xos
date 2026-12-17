/**
 * @file op-pullout-halfedge-preprocess.h
 * @brief Op pullout halfedge preprocess for halfedge mesh.
 */

#ifndef TS_SURFACE_OPERATOR_EDGE_OP_PULLOUT_HALFEDGE_PREPROCESS_H
#define TS_SURFACE_OPERATOR_EDGE_OP_PULLOUT_HALFEDGE_PREPROCESS_H

#include "base/require.h"
#include "base/containers/flat-set.h"
#include "base/containers/noncopyable.h"
#include "base/math/vector.h"
#include "surface/mesh.h"

namespace XOS::TS::Surface::EdgeOps {

/**
 * @brief operation pullout halfedge preprocess for edge editing.
 */
class OPPulloutHalfedgePreprocess final : public XOS::TS::Base::Noncopyable {
    friend class OP;

public:

    /**
     * @brief Retains shared ownership of the mesh for the lifetime of this operation pullout
     * halfedge preprocess.
     * @param mesh Shared mesh handle.
     */
    OPPulloutHalfedgePreprocess(std::shared_ptr<Mesh> mesh);

    /**
     * @brief Partition for edge editing.
     */
    struct Partition {
        /**
         * @brief Join the last segment to the first.
         */
        std::vector<Halfedge> halfedges_;

        /**
         * @brief Whether the path is closed.
         */
        bool closed_ = false;

        /**
         * @brief Initializes the partition with its default state.
         */
        inline Partition() = default;

        /**
         * @brief Transfers the partition state from another instance.
         * @param other Instance whose contents can be moved.
         */
        Partition(Partition&& other) {
            operator=(std::move(other));
        }

        /**
         * @brief Replaces the current state by moving from the source instance.
         * @param other Source instance whose state is moved.
         * @return Reference to the updated instance.
         */
        Partition& operator=(Partition&& other) {
            halfedges_ = std::move(other.halfedges_);
            closed_    = other.closed_;
            return *this;
        }
    };

    /**
     * @brief Checks whether the operation pullout halfedge preprocess contains no elements.
     * @return True when the active range is empty.
     */
    bool Empty() const;

    /**
     * @brief Retrieves the partitions of the operation pullout halfedge preprocess.
     * @return Borrowed partitions reference, valid while the underlying storage is unchanged.
     */
    const std::vector<Partition>& Partitions() const;

    /**
     * @brief Returns an iterator to the first element.
     */
    void Begin();

    /**
     * @brief Adds a connection between the specified endpoints.
     * @param edge Edge to process.
     */
    void AddEdge(const Edge& edge);

    /**
     * @brief Completes the current operation pullout halfedge preprocess operation.
     */
    void End();

private:

    /**
     * @brief Tests whether the operation pullout halfedge preprocess is halfedge in pool.
     * @param halfedge Directed halfedge in the active mesh.
     * @return True when the operation pullout halfedge preprocess is halfedge in pool.
     */
    bool IsHalfedgeInPool(const Halfedge& halfedge) const;

    /**
     * @brief Shared ownership of the related mesh.
     */
    std::shared_ptr<Mesh> related_mesh_;

    /**
     * @brief Partitions in storage order.
     */
    std::vector<Partition> partitions_;

    /**
     * @brief Halfedges.
     */
    Base::FlatSet<Halfedge> halfedges_;
};

}

#endif
