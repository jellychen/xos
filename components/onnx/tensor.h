/**
 * @file tensor.h
 * @brief Provides safe CPU tensor creation and access for native ONNX Runtime values.
 */

#ifndef XOS_ONNX_TENSOR_H
#define XOS_ONNX_TENSOR_H

#include <onnxruntime_cxx_api.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace XOS::Onnx {

namespace Detail {

/**
 * @brief Verifies that a concrete tensor shape matches the provided storage.
 * @param shape Concrete dimensions. An empty shape describes a scalar.
 * @param valueCount Number of values in the supplied storage.
 * @param elementBytes Bytes used per value in the supplied storage.
 * @throws std::invalid_argument If the shape or storage size is invalid or out of range.
 */
void ValidateTensorShape(
    std::span<const std::int64_t> shape,
    std::size_t                   valueCount,
    std::size_t                   elementBytes);

/**
 * @brief Ensures a native value is a CPU-accessible tensor of the requested element type.
 * @param value Borrowed native value.
 * @param type Expected ONNX tensor element type.
 * @return Element count in the tensor.
 * @throws std::invalid_argument If the value is null, non-tensor, on a device or of another type.
 * @throws Ort::Exception If the runtime cannot query the tensor properties.
 */
[[nodiscard]] std::size_t GetCpuTensorSize(const Ort::Value& value, ONNXTensorElementDataType type);

}

/**
 * @brief Allocates an owning CPU tensor and copies its values.
 * @tparam T An element type supported by the ONNX Runtime C++ API.
 * @param shape Concrete dimensions. An empty shape describes a scalar.
 * @param values Borrowed contiguous elements in row-major order.
 * @return An owning tensor independent of the input storage.
 * @throws std::invalid_argument If the shape and buffer size are incompatible.
 * @throws Ort::Exception If allocation fails.
 */
template <typename T>
[[nodiscard]] Ort::Value MakeTensor(
    std::span<const std::int64_t> shape,
    std::span<const T>            values) {
    Detail::ValidateTensorShape(shape, values.size(), sizeof(T));

    // The Runtime's default CPU allocator owns the output storage.
    Ort::AllocatorWithDefaultOptions allocator;
    Ort::Value tensor = Ort::Value::CreateTensor<T>(allocator, shape.data(), shape.size());
    if (!values.empty()) {
        std::ranges::copy(values, tensor.GetTensorMutableData<T>());
    }
    return tensor;
}

/**
 * @brief Allocates an owning CPU tensor from inline dimensions.
 * @tparam T An element type supported by the ONNX Runtime C++ API.
 * @param shape Concrete dimensions. An empty list describes a scalar.
 * @param values Borrowed contiguous elements in row-major order.
 * @return An owning copy of the data.
 * @throws std::exception If shape validation or allocation fails.
 */
template <typename T>
[[nodiscard]] Ort::Value MakeTensor(
    std::initializer_list<std::int64_t> shape,
    std::span<const T>                  values) {
    return MakeTensor<T>(std::span(shape.begin(), shape.size()), values);
}

/**
 * @brief Creates a CPU tensor using an existing mutable element buffer.
 * @tparam T An element type supported by the ONNX Runtime C++ API.
 * @param shape Concrete dimensions, borrowed through construction.
 * @param values Contiguous storage that must remain alive and at the same address until
 *        the tensor and all reads from it are finished.
 * @return A tensor that borrows the values. Empty tensors carry no borrowed elements.
 * @throws std::invalid_argument If the shape and buffer size are incompatible.
 * @throws Ort::Exception If the runtime fails to create the tensor.
 */
template <typename T>
[[nodiscard]] Ort::Value MakeTensorView(std::span<const std::int64_t> shape, std::span<T> values) {
    Detail::ValidateTensorShape(shape, values.size(), sizeof(T));
    if (values.empty()) {
        // A zero-length span may have no address to pass to the native borrowed-buffer API.
        Ort::AllocatorWithDefaultOptions allocator;
        return Ort::Value::CreateTensor<T>(allocator, shape.data(), shape.size());
    }
    const auto memory = Ort::MemoryInfo::CreateCpu(OrtDeviceAllocator, OrtMemTypeDefault);
    return Ort::Value::CreateTensor<T>(
        memory, values.data(), values.size(), shape.data(), shape.size());
}

/**
 * @brief Borrows typed values from a CPU tensor after checking its element type and device.
 * @tparam T The element type stored in the tensor.
 * @param value Native tensor, which must outlive the returned span.
 * @return A read-only row-major view of the tensor values.
 * @throws std::exception If the value is inaccessible or has a different type.
 */
template <typename T>
[[nodiscard]] std::span<const T> GetTensorData(const Ort::Value& value) {
    const auto count = Detail::GetCpuTensorSize(value, Ort::TypeToTensorType<T>::type);
    if (count == 0) {
        return {};
    }
    return {value.GetTensorData<T>(), count};
}

/**
 * @brief Builds an owning CPU string tensor, preserving embedded NUL bytes.
 * @param shape Concrete dimensions. An empty shape describes a scalar.
 * @param values Borrowed strings in row-major order.
 * @return Native tensor with independent string storage.
 * @throws std::invalid_argument If the string count does not match the shape.
 * @throws Ort::Exception If the runtime fails to create or fill the tensor.
 */
[[nodiscard]] Ort::Value MakeStringTensor(
    std::span<const std::int64_t>     shape,
    std::span<const std::string_view> values);

/**
 * @brief Copies the elements of a CPU string tensor.
 * @param value Native string tensor.
 * @return Owned strings in row-major order, including any embedded NUL bytes.
 * @throws std::exception If the value is invalid, inaccessible or has a different type.
 */
[[nodiscard]] std::vector<std::string> GetStringTensorData(const Ort::Value& value);

}

#endif
