/**
 * @file require.h
 * @brief Opaque ownership of the kernel distance grid.
 */

#ifndef TS_VOXELS_REQUIRE_H
#define TS_VOXELS_REQUIRE_H

#include <memory>

namespace XOS::TS::Detail {
class DistanceGrid;
using DistanceGridPtr = std::shared_ptr<DistanceGrid>;
}

#endif
