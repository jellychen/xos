/**
 * @file component-map.h
 * @brief Records the source numbering of a compacted shell.
 * @details Adapted from SolidCore split and history operations. See solid/NOTICE.
 */

#ifndef TS_SOLID_TOPO_COMPONENT_MAP_H
#define TS_SOLID_TOPO_COMPONENT_MAP_H

#include <cstdint>
#include <vector>

namespace XOS::TS::Solid::Detail {

/**
 * @brief Maps compact shell ids to the input face batch and shared vertex table.
 */
struct ComponentMap {
    /**
     * @brief Original ids in local face and vertex order respectively.
     */
    std::vector<std::uint32_t> faces_, vertices_;
};

}

#endif
