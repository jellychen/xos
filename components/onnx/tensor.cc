/**
 * @file tensor.cc
 * @brief Implements validation and string data handling for CPU tensors.
 */

#include "tensor.h"

#include <limits>

namespace XOS::Onnx {

namespace Detail {

/**
 * @brief Computes the concrete shape volume without overflowing the Runtime's shape size.
 * @param shape Concrete tensor dimensions.
 * @param valueCount Number of supplied elements.
 * @param elementBytes Size of each element in the input buffer.
 * @throws std::invalid_argument If any dimension, size or resulting byte count is invalid.
 */
void ValidateTensorShape(
    std::span<const std::int64_t> shape,
    std::size_t                   valueCount,
    std::size_t                   elementBytes) {
    // Scalars have one element. Check nonzero dimensions even for an empty tensor so
    // products involved in native shape calculations stay representable.
    std::uint64_t extent = 1;
    bool          empty  = false;
    for (const auto dimension : shape) {
        if (dimension < 0) {
            throw std::invalid_argument("Tensor dimensions must be concrete and nonnegative");
        }
        if (dimension == 0) {
            empty = true;
            continue;
        }

        const auto width = static_cast<std::uint64_t>(dimension);
        if (extent > std::numeric_limits<std::int64_t>::max() / width) {
            throw std::invalid_argument("Tensor shape exceeds the ONNX Runtime size limit");
        }
        extent *= width;
    }
    if ((empty ? 0 : extent) != valueCount ||
        valueCount > std::numeric_limits<std::size_t>::max() / elementBytes) {
        throw std::invalid_argument("Tensor buffer size does not match the shape");
    }
}

/**
 * @brief Rejects data access to incompatible native values before obtaining pointers.
 * @param value Native ONNX Runtime value.
 * @param type Expected tensor element type.
 * @return Number of elements in the checked tensor.
 * @throws std::exception If the value is null, on another device or of an incompatible type.
 */
std::size_t GetCpuTensorSize(const Ort::Value& value, ONNXTensorElementDataType type) {
    if (static_cast<const OrtValue*>(value) == nullptr || !value.IsTensor()) {
        throw std::invalid_argument("Expected an ONNX Runtime tensor");
    }

    // Runtime tensor getters do not check T or transfer storage from an accelerator.
    const auto info = value.GetTensorTypeAndShapeInfo();
    if (info.GetElementType() != type) {
        throw std::invalid_argument("ONNX Runtime tensor has a different element type");
    }
    if (value.GetTensorMemoryInfo().GetDeviceType() != OrtMemoryInfoDeviceType_CPU) {
        throw std::invalid_argument("Tensor storage is not accessible on the CPU");
    }
    return info.GetElementCount();
}

}

/**
 * @brief Allocates string storage and copies each complete string into the Runtime.
 * @param shape Concrete tensor dimensions.
 * @param values String data, borrowed through construction.
 * @return An owning string tensor.
 * @throws std::exception If the shape, allocation or string copy fails.
 */
Ort::Value MakeStringTensor(
    std::span<const std::int64_t>     shape,
    std::span<const std::string_view> values) {
    Detail::ValidateTensorShape(shape, values.size(), sizeof(std::string));
    Ort::AllocatorWithDefaultOptions allocator;
    auto                             tensor = Ort::Value::CreateTensor(
        allocator, shape.data(), shape.size(), ONNX_TENSOR_ELEMENT_DATA_TYPE_STRING);

    // The resize API preserves byte lengths for strings containing embedded NULs.
    for (std::size_t index = 0; index < values.size(); ++index) {
        const auto value = values[index];
        if (!value.empty()) {
            std::ranges::copy(
                value, tensor.GetResizedStringTensorElementBuffer(index, value.size()));
        }
    }
    return tensor;
}

/**
 * @brief Extracts each string with its full byte length.
 * @param value CPU string tensor.
 * @return Owned strings in tensor order.
 * @throws std::exception If type validation or extraction fails.
 */
std::vector<std::string> GetStringTensorData(const Ort::Value& value) {
    const auto count = Detail::GetCpuTensorSize(value, ONNX_TENSOR_ELEMENT_DATA_TYPE_STRING);
    std::vector<std::string> strings;
    strings.reserve(count);
    for (std::size_t index = 0; index < count; ++index) {
        strings.push_back(value.GetStringTensorElement(index));
    }
    return strings;
}

}
