/**
 * @file constants.h
 * @brief Constants for halfedge mesh.
 */

#ifndef TS_SURFACE_CONSTANTS_H
#define TS_SURFACE_CONSTANTS_H

#include "base/require.h"

namespace XOS::TS::Surface {

/**
 * @brief Maximum elements sharing a copy-on-write property page.
 */
constexpr const size_t kSegmentCellSize = 512;

}

#endif
