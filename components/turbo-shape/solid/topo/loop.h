/**
 * @file loop.h
 * @brief Describes an outer or inner loop of a boundary face.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_TOPO_LOOP_H
#define TS_SOLID_TOPO_LOOP_H

#include <cstdint>

namespace XOS::TS::Solid {

/**
 * @brief One closed, oriented run of uses. The first loop of each face is its exterior.
 */
struct Loop {
    /**
     * @brief Parent face index, first use index and number of consecutive uses.
     */
    std::uint32_t face_, first_, size_;
};

}

#endif
