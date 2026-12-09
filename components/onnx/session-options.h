/**
 * @file session-options.h
 * @brief Configures the standard ONNX Runtime session factories.
 */

#ifndef XOS_ONNX_SESSION_OPTIONS_H
#define XOS_ONNX_SESSION_OPTIONS_H

#include "acceleration-mode.h"
#include "provider-options.h"

#include <onnxruntime_cxx_api.h>

#include <vector>

namespace XOS::Onnx {

/**
 * @brief Settings applied to every candidate session, including a CPU retry.
 */
struct SessionOptions {
    /**
     * @brief Provider and fallback policy.
     */
    AccelerationMode acceleration_ = AccelerationMode::CPU;

    /**
     * @brief Explicit accelerator candidates in attempt order. Empty selects known accelerators.
     */
    std::vector<ProviderOptions> providers_;

    /**
     * @brief Number of intra-operator threads. Zero leaves the Runtime default.
     */
    int intra_op_threads_ = 0;

    /**
     * @brief Native level of graph optimization.
     */
    GraphOptimizationLevel optimization_ = ORT_ENABLE_ALL;
};

}

#endif
