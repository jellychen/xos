/**
 * @file op-garbage-collection.cc
 * @brief Op garbage collection for halfedge mesh.
 */

#include "op.h"

namespace XOS::TS::Surface::MiscOps {

/**
 * @brief Retrieves the force garbage collection of the misc editing operation.
 * @return True if the requested operation succeeds.
 */
bool OP::ForceGarbageCollection() {
    if (mesh_) {
        /*
         * Garbage collect mesh.
         */
        mesh_->GarbageCollection();

        return true;
    }

    return false;
}

/**
 * @brief Compacts live mesh elements and remaps their connectivity and properties.
 * @param usageRate Usage rate.
 * @return True if the requested operation succeeds.
 */
bool OP::GarbageCollection(float usageRate) {
    if (!mesh_) {
        return false;
    }

    if (usageRate >= MemUsageRate()) {
        /*
         * Force garbage collection.
         */
        ForceGarbageCollection();
    }

    return true;
}

}
