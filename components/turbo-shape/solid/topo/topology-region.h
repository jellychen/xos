/**
 * @file topology-region.h
 * @brief Associates material or void regions with their bounding shells.
 * @details C++20 adaptation of SolidCraft kernel-api topology. See solid/NOTICE.
 */

#ifndef TS_SOLID_TOPO_TOPOLOGY_REGION_H
#define TS_SOLID_TOPO_TOPOLOGY_REGION_H

#include <vector>

namespace XOS::TS::Solid {

/**
 * @brief Region holding shell records before numbering or indices afterwards.
 */
template <class Shell>
struct TopologyRegion {
    /**
     * @brief Bounding shells, outer shell first for a bounded region.
     */
    std::vector<Shell> shells_;

    /**
     * @brief Whether a bounded region represents a cavity.
     */
    bool void_ = false;
};

}

#endif
