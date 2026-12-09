/**
 * @file prediction.cc
 * @brief Runs common float32 models directly from contiguous caller values.
 */

#include "session.h"
#include "operation-error.h"
#include "tensor.h"

#include <limits>
#include <optional>
#include <utility>

namespace XOS::Onnx {

namespace {

/**
 * @brief Formats concrete or symbolic dimensions for a validation message.
 * @param shape Dimensions, with negative values representing unknown sizes.
 * @return A bracketed shape, using a question mark for a dynamic dimension.
 */
std::string DescribeShape(std::span<const std::int64_t> shape) {
    std::string text = "[";
    for (const auto dimension : shape) {
        if (text.size() > 1) {
            text += ", ";
        }
        text += dimension < 0 ? "?" : std::to_string(dimension);
    }
    return text + "]";
}

/**
 * @brief Reads tensor metadata after verifying the model contract.
 * @param type Native model value type information.
 * @param name Model input or output name used in errors.
 * @param error Category for the input or output validation failure.
 * @return Tensor metadata borrowed from type.
 * @throws Detail::OperationError If the model value is not a float32 tensor.
 */
Ort::ConstTensorTypeAndShapeInfo
RequireFloatTensor(const Ort::TypeInfo& type, const std::string& name, ErrorCode error) {
    if (type.GetONNXType() == ONNX_TYPE_TENSOR) {
        // The ONNX protobuf and Runtime enums share the same element type numbers.
        const auto tensor      = type.GetTensorTypeAndShapeInfo();
        const auto elementType = tensor.GetElementType();
        if (elementType == ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT) {
            return tensor;
        }

        const auto& label =
            ONNX_NAMESPACE::TensorProto_DataType_Name(static_cast<int>(elementType));
        const auto actual = label.empty() ? std::to_string(static_cast<int>(elementType)) : label;
        throw Detail::OperationError(
            error, "Predict expects float32 for model value '" + name + "', found " + actual);
    }
    throw Detail::OperationError(
        error,
        "Predict requires a float32 tensor for model value '" + name +
            "'. Use TryRun for native values");
}

/**
 * @brief Resolves one unknown dimension from the number of supplied values.
 * @param shape Model dimensions to resolve in place.
 * @param valueCount Number of contiguous float32 values.
 * @param name Input name used in errors.
 * @throws Detail::OperationError If inference is ambiguous or the values cannot fit the shape.
 */
void ResolveInputShape(
    std::vector<std::int64_t>& shape,
    std::size_t                valueCount,
    const std::string&         name) {
    // Track the unknown dimension and the product of all known dimensions.
    std::optional<std::size_t> dynamicIndex;
    std::size_t                fixedSize = 1;
    for (std::size_t index = 0; index < shape.size(); ++index) {
        const auto dimension = shape[index];
        if (dimension < 0) {
            if (dynamicIndex) {
                throw Detail::OperationError(
                    ErrorCode::INVALID_INPUT,
                    "Input '" + name + "' has shape " + DescribeShape(shape) +
                        ". Provide all dimensions explicitly");
            }
            dynamicIndex = index;
            continue;
        }
        if (!std::in_range<std::size_t>(dimension) ||
            (dimension > 0 && fixedSize > std::numeric_limits<std::size_t>::max() /
                                              static_cast<std::size_t>(dimension))) {
            throw Detail::OperationError(
                ErrorCode::INVALID_INPUT, "Input '" + name + "' exceeds the supported tensor size");
        }
        fixedSize *= static_cast<std::size_t>(dimension);
    }

    if (!dynamicIndex) {
        return;
    }
    if (fixedSize == 0 || valueCount % fixedSize != 0 ||
        !std::in_range<std::int64_t>(valueCount / fixedSize)) {
        throw Detail::OperationError(
            ErrorCode::INVALID_INPUT,
            "Cannot derive input '" + name + "' of shape " + DescribeShape(shape) + " from " +
                std::to_string(valueCount) + " values. Provide the concrete shape");
    }
    shape[*dynamicIndex] = static_cast<std::int64_t>(valueCount / fixedSize);
}

/**
 * @brief Creates a float32 input after comparing concrete and model dimensions.
 * @param name Name of the input used in errors.
 * @param expected Model shape with any symbolic dimensions.
 * @param actual Concrete input shape.
 * @param values Input values borrowed for construction.
 * @return An owning CPU input tensor.
 * @throws Detail::OperationError If the dimensions or element count do not match.
 * @throws Ort::Exception If the runtime cannot allocate the tensor.
 */
Ort::Value MakePredictionInput(
    const std::string&            name,
    std::span<const std::int64_t> expected,
    std::span<const std::int64_t> actual,
    std::span<const float>        values) {
    if (expected.size() != actual.size()) {
        throw Detail::OperationError(
            ErrorCode::INVALID_INPUT,
            "Input '" + name + "' expects shape " + DescribeShape(expected) + ", received " +
                DescribeShape(actual));
    }

    // Static dimensions must agree. A symbolic dimension accepts any concrete nonnegative size.
    for (std::size_t index = 0; index < actual.size(); ++index) {
        if (actual[index] < 0 || (expected[index] >= 0 && actual[index] != expected[index])) {
            throw Detail::OperationError(
                ErrorCode::INVALID_INPUT,
                "Input '" + name + "' expects shape " + DescribeShape(expected) + ", received " +
                    DescribeShape(actual));
        }
    }

    try {
        return MakeTensor<float>(actual, values);
    } catch (const std::invalid_argument& error) {
        throw Detail::OperationError(
            ErrorCode::INVALID_INPUT,
            "Input '" + name + "' with shape " + DescribeShape(actual) + " received " +
                std::to_string(values.size()) + " values: " + error.what());
    }
}

}

/**
 * @brief Predicts using dimensions inferred from the model.
 * @param values Borrowed float32 input values.
 * @return Owned prediction or a recoverable error.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
Result<FloatTensor> Session::Predict(std::span<const float> values) {
    return PredictFloat(values, nullptr);
}

/**
 * @brief Adapts inline values to the span-based predictor.
 * @param values Inline float32 input values.
 * @return Owned prediction or a recoverable error.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
Result<FloatTensor> Session::Predict(std::initializer_list<float> values) {
    return Predict(std::span(values.begin(), values.size()));
}

/**
 * @brief Predicts using explicitly supplied dimensions.
 * @param values Borrowed float32 input values.
 * @param shape Borrowed concrete dimensions.
 * @return Owned prediction or a recoverable error.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
Result<FloatTensor> Session::Predict(
    std::span<const float>        values,
    std::span<const std::int64_t> shape) {
    return PredictFloat(values, &shape);
}

/**
 * @brief Adapts inline dimensions to the span-based predictor.
 * @param values Borrowed float32 input values.
 * @param shape Inline concrete dimensions.
 * @return Owned prediction or a recoverable error.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
Result<FloatTensor> Session::Predict(
    std::span<const float>              values,
    std::initializer_list<std::int64_t> shape) {
    return Predict(values, std::span(shape.begin(), shape.size()));
}

/**
 * @brief Prepares the input, runs inference and owns the contents of the resulting tensor.
 * @param values Borrowed input elements.
 * @param shape Optional explicit input shape, valid through inference.
 * @return Owned float32 prediction or a categorized diagnostic.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
Result<FloatTensor> Session::PredictFloat(
    std::span<const float>               values,
    const std::span<const std::int64_t>* shape) {
    return Detail::TryOperation("Predict with ONNX", ErrorCode::RUNTIME_FAILURE, [&] {
        // Predict applies to a single tensor pair. Native feeds cover multi-value models.
        if (input_names_.size() != 1) {
            throw Detail::OperationError(
                ErrorCode::INVALID_INPUT,
                "Predict expects one model input, found " + std::to_string(input_names_.size()) +
                    ". Use TryRun or TryRunNamed");
        }
        if (output_names_.size() != 1) {
            throw Detail::OperationError(
                ErrorCode::INVALID_OUTPUT,
                "Predict expects one model output, found " + std::to_string(output_names_.size()) +
                    ". Use TryRun or TryRunNamed");
        }

        // Read both types before executing the graph so an incompatible model fails immediately.
        const auto inputType  = GetInputTypeInfo(0);
        const auto outputType = GetOutputTypeInfo(0);
        const auto expected =
            RequireFloatTensor(inputType, input_names_.front(), ErrorCode::INVALID_INPUT)
                .GetShape();
        static_cast<void>(
            RequireFloatTensor(outputType, output_names_.front(), ErrorCode::INVALID_OUTPUT));

        // Keep any inferred dimensions alive until the runtime has copied the input shape.
        std::vector<std::int64_t>     inferred;
        std::span<const std::int64_t> actual;
        if (shape == nullptr) {
            inferred = expected;
            ResolveInputShape(inferred, values.size(), input_names_.front());
            actual = inferred;
        } else {
            actual = *shape;
        }

        const auto  input   = MakePredictionInput(input_names_.front(), expected, actual, values);
        const auto  outputs = Run(input);
        const auto& output  = outputs.front();
        try {
            const auto data = GetTensorData<float>(output);
            return FloatTensor{
                output.GetTensorTypeAndShapeInfo().GetShape(),
                std::vector<float>(data.begin(), data.end()),
            };
        } catch (const std::invalid_argument& error) {
            throw Detail::OperationError(
                ErrorCode::INVALID_OUTPUT,
                "Output '" + output_names_.front() + "': " + error.what());
        }
    });
}

}
