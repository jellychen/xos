/**
 * @file codec-step.h
 * @brief Describes one invocation of a native codec.
 */

#ifndef NXR_COMPONENTS_ZLIB_CODEC_STEP_H
#define NXR_COMPONENTS_ZLIB_CODEC_STEP_H

#include <cstddef>

namespace XOS::Zlib::Detail {

/**
 * @brief Reports progress bounded by the current input and output spans.
 */
struct CodecStep {
    /**
     * @brief Input bytes consumed and output bytes initialized.
     */
    std::size_t consumed_;
    std::size_t produced_;

    /**
     * @brief Whether the current member reached its logical end.
     */
    bool complete_;

    /**
     * @brief Whether another call with output capacity is needed to drain the operation.
     */
    bool needs_output_;
};

}  // namespace XOS::Zlib::Detail

#endif
