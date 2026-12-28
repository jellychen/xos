/**
 * @file volume-distribution.h
 * @brief Immutable homogeneous phase mixture shared by material snapshots.
 */
#ifndef NXR_RENDER_SVM_NODES_VOLUME_DISTRIBUTION_H
#define NXR_RENDER_SVM_NODES_VOLUME_DISTRIBUTION_H

#include "volume-lobe.h"

#include <vector>

namespace XOS::Nerion::Detail {

/**
 * @brief Keep each distinct angular component once, irrespective of graph fan-out.
 */
struct VolumeDistribution {
    /**
     * @brief Positive scattering terms in deterministic graph order.
     */
    std::vector<VolumeLobe> lobes_;
};

}

#endif
