/**
 * @file acceleration-mode.h
 * @brief Defines policies for selecting an ONNX Runtime execution provider.
 */

#ifndef XOS_ONNX_ACCELERATION_MODE_H
#define XOS_ONNX_ACCELERATION_MODE_H

namespace XOS::Onnx {

/**
 * @brief Controls provider selection and ONNX Runtime CPU fallback.
 */
enum class AccelerationMode {
    /**
     * @brief Use only the standard CPU execution provider.
     */
    CPU,

    /**
     * @brief Prefer a configured accelerator and allow CPU fallback.
     */
    PREFER_HARDWARE,

    /**
     * @brief Require an accelerator and disable ONNX Runtime's CPU graph fallback.
     */
    REQUIRE_HARDWARE,
};

}

#endif
