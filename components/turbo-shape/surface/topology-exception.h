/**
 * @file topology-exception.h
 * @brief Reports topology failures during surface operations.
 */

#ifndef TS_SURFACE_TOPOLOGY_EXCEPTION_H
#define TS_SURFACE_TOPOLOGY_EXCEPTION_H

#include "base/require.h"

namespace XOS::TS::Surface {

/**
 * @brief Topology exception for halfedge connectivity.
 */
class TopologyException : public std::logic_error {
public:

    /**
     * @brief Initializes the topology exception from the supplied parameters.
     * @param what What.
     */
    TopologyException(const std::string& what) : std::logic_error(what) {
    }
};
}

#endif
