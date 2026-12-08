/**
 * @file raster-instance-upload.h
 * @brief Track the placement data written while preparing a native instance batch.
 */

#ifndef NXR_ADAPTER_RASTER_INSTANCE_UPLOAD_H
#define NXR_ADAPTER_RASTER_INSTANCE_UPLOAD_H

#include <cstddef>

namespace XOS::Nerion::Detail {

/**
 * @brief Counts from packing one batch, independent of the backend's upload policy.
 */
struct RasterInstanceUpload {
    /**
     * @brief Active entries written to this batch's separate Morph influence block.
     */
    std::size_t influences_{};

    /**
     * @brief Placements whose native records were created or changed.
     */
    std::size_t modified_{};
};

}  // namespace XOS::Nerion::Detail
#endif
