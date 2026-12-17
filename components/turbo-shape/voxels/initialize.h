/**
 * @file initialize.h
 * @brief Initialize for volume modeling.
 */

#ifndef TS_VOXELS_INITIALIZE_H
#define TS_VOXELS_INITIALIZE_H

#include "base/require.h"

namespace XOS::TS {

/**
 * @brief Preserves the initialization entry point for the self-contained voxel backend.
 */
void InitializeVoxelContext();

}

#endif
