/**
 * @file initialize.cc
 * @brief Preserves the voxel initialization entry point for existing kernel clients.
 */

#include "initialize.h"

namespace XOS::TS {

/**
 * @brief The sparse grid owns all of its data and requires no global registration.
 */
void InitializeVoxelContext() {
}
}
