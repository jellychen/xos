/**
 * @file copy-color.h
 * @brief Copy a whole color subresource into a destination region without sampling.
 */

#ifndef NXR_RENDER_ADAPTER_PASS_COPY_COLOR_H
#define NXR_RENDER_ADAPTER_PASS_COPY_COLOR_H

namespace XOS::Nerion::Detail {

/**
 * @brief Transfer between distinct color attachments of the same format.
 */
struct CopyColorPass {
    /**
     * @brief Completed single-sample image in the frame target table.
     */
    unsigned source_;

    /**
     * @brief Destination in the frame target table.
     */
    unsigned target_;

    /**
     * @brief Top-left destination offset in physical texels. Zero copies to the image origin.
     */
    int destination_x_{};
    int destination_y_{};
};

}  // namespace XOS::Nerion::Detail
#endif
