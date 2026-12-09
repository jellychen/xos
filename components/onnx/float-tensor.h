/**
 * @file float-tensor.h
 * @brief Defines an owning float32 prediction result.
 */

#ifndef XOS_ONNX_FLOAT_TENSOR_H
#define XOS_ONNX_FLOAT_TENSOR_H

#include <cstdint>
#include <vector>

namespace XOS::Onnx {

/**
 * @brief A CPU prediction with concrete dimensions and owned row-major float32 values.
 */
struct FloatTensor {
    /**
     * @brief Concrete dimensions. An empty shape denotes a scalar.
     */
    std::vector<std::int64_t> shape_;

    /**
     * @brief Prediction values, usable after the inference session is destroyed.
     */
    std::vector<float> values_;
};

}

#endif
