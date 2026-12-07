/**
 * @file copy-color.h
 * @brief Copy a whole native color image without changing its pixels.
 */

#ifndef NXR_ADAPTER_PASS_COPY_COLOR_H
#define NXR_ADAPTER_PASS_COPY_COLOR_H

namespace XOS::Nerion::Detail {

/**
 * @brief Transfer between distinct, identically sized and formatted color attachments.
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
};

}  // namespace XOS::Nerion::Detail
#endif
