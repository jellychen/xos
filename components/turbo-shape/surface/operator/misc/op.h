/**
 * @file op.h
 * @brief Op for halfedge mesh.
 */

#ifndef TS_SURFACE_OPERATOR_MISC_OP_H
#define TS_SURFACE_OPERATOR_MISC_OP_H

#include "base/require.h"
#include "base/containers/nonheap.h"
#include "surface/mesh.h"

namespace XOS::TS::Surface::MiscOps {

/**
 * @brief Applies misc editing operations to the active mesh.
 */
class OP final : public XOS::TS::Base::Nonheap {
public:

    /**
     * @brief Retains shared ownership of the mesh for the lifetime of this misc editing operation.
     * @param mesh Shared mesh handle passed by reference.
     */
    OP(std::shared_ptr<Mesh>& mesh);

    /**
     * @brief Retrieves the mem usage rate of the misc editing operation.
     * @return Mem usage rate.
     */
    float MemUsageRate() const;

    /**
     * @brief Retrieves the force garbage collection of the misc editing operation.
     * @return True if the requested operation succeeds.
     */
    bool ForceGarbageCollection();

    /**
     * @brief Compacts live mesh elements and remaps their connectivity and properties.
     * @param usageRate Usage rate.
     * @return True if the requested operation succeeds.
     */
    bool GarbageCollection(float usageRate = 0.7);

    /**
     * @brief Dumps the cxx code.
     * @return True if the requested operation succeeds.
     */
    bool DumpCxxCode() const;

private:

    /**
     * @brief Surface mesh used by the current operation.
     */
    std::shared_ptr<Mesh>& mesh_;
};

}

#endif
