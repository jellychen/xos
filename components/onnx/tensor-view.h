/**
 * @file tensor-view.h
 * @brief Describes a typed view of an inference output tensor.
 */

#ifndef XOS_ONNX_TENSOR_VIEW_H
#define XOS_ONNX_TENSOR_VIEW_H

#include <cstdint>
#include <span>
#include <vector>

namespace XOS::Onnx {

/**
 * @brief Owns concrete dimensions and borrows contiguous values from an inference result.
 * @tparam T Element type of the borrowed CPU tensor.
 */
template <typename T>
struct TensorView {
    /**
     * @brief Concrete output shape. An empty shape describes a scalar.
     */
    std::vector<std::int64_t> shape_;

    /**
     * @brief Row-major output values. Keep the owning InferenceOutputs alive while using this view.
     */
    std::span<const T> values_;
};

}

#endif
