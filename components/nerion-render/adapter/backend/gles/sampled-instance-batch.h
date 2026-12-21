/**
 * @file sampled-instance-batch.h
 * @brief Retained GLES binding shared by repeated subpixel samples.
 */

#ifndef NXR_RENDER_ADAPTER_GLES_SAMPLED_INSTANCE_BATCH_H
#define NXR_RENDER_ADAPTER_GLES_SAMPLED_INSTANCE_BATCH_H

#include "gl.h"

#include <cstddef>

namespace XOS::Nerion::Detail {

/**
 * @brief Native instance range that remains unchanged through later samples of this frame.
 */
struct GlesSampledInstanceBatch {
    /**
     * @brief Number of placements covered by the binding.
     */
    std::size_t count_{};

    /**
     * @brief Texture or buffer name, selected by the device's instance threshold.
     */
    GLuint name_{};

    /**
     * @brief Whether the texture stores only origins and color.
     */
    bool compact_{};
};

}  // namespace XOS::Nerion::Detail
#endif
