/**
 * @file raster-instance-upload.h
 * @brief Track the placement data written while preparing a native instance batch.
 */

#ifndef NXR_RENDER_ADAPTER_RASTER_INSTANCE_UPLOAD_H
#define NXR_RENDER_ADAPTER_RASTER_INSTANCE_UPLOAD_H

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
     * @brief Bytes created or changed in the packed records before any backend transfer.
     */
    std::size_t written_bytes_{};

    /**
     * @brief Half-open record range touched by the packer, empty when no bytes changed.
     */
    std::size_t first_changed_{};
    std::size_t end_changed_{};

    /**
     * @brief Half-open interval of writes in the clip matrix, or empty at zero.
     */
    std::size_t first_clip_changed_{};
    std::size_t end_clip_changed_{};

    /**
     * @brief Half-open interval of writes outside the clip matrix, or empty at zero.
     * @details Includes model, normal basis, Morph indices and tint.
     */
    std::size_t first_attribute_changed_{};
    std::size_t end_attribute_changed_{};
};

}  // namespace XOS::Nerion::Detail
#endif
