/**
 * @file inference-outputs.h
 * @brief Owns the results of a named inference request.
 */

#ifndef XOS_ONNX_INFERENCE_OUTPUTS_H
#define XOS_ONNX_INFERENCE_OUTPUTS_H

#include "operation-error.h"
#include "tensor-view.h"
#include "tensor.h"

#include <string>
#include <string_view>
#include <vector>

namespace XOS::Onnx {

class InferenceRequest;

/**
 * @brief Owns native output values and provides typed access by model output name.
 * @details Returned values and views borrow storage from this object. Each inference run creates
 *          its own output object, so a later run can use the same request independently.
 */
class InferenceOutputs {
public:

    /**
     * @brief Outputs own native values and transfer them by moving.
     * @param other Source output collection.
     */
    InferenceOutputs(const InferenceOutputs& other) = delete;

    /**
     * @brief Moves the native values and names from another output collection.
     * @param other Source output collection.
     */
    InferenceOutputs(InferenceOutputs&& other) noexcept = default;

    /**
     * @brief Replaces the outputs with the values and names from another collection.
     * @param other Source output collection.
     * @return This output collection.
     */
    InferenceOutputs& operator=(InferenceOutputs&& other) noexcept = default;

    /**
     * @brief Reports the outputs returned by the inference request.
     * @return Names in result order, borrowed from this object.
     */
    [[nodiscard]] const std::vector<std::string>& GetOutputNames() const& noexcept;

    /**
     * @brief Finds an output by name for native access to any Runtime value kind.
     * @param name Exact model output name.
     * @return Borrowed native value or null if the output was not returned.
     */
    [[nodiscard]] const Ort::Value* FindOutput(std::string_view name) const& noexcept;

    /**
     * @brief Disables borrowing output names from a temporary result owner.
     * @return No value. This overload is deleted.
     */
    const std::vector<std::string>& GetOutputNames() const&& = delete;

    /**
     * @brief Disables borrowing a native value from a temporary result owner.
     * @param name Exact model output name.
     * @return No value. This overload is deleted.
     */
    const Ort::Value* FindOutput(std::string_view name) const&& = delete;

    /**
     * @brief Reads a numeric CPU output tensor with a checked element type.
     * @tparam T Expected ONNX Runtime C++ element type. The default is float32.
     * @param name Output name. An empty name selects the only output in a single-output result.
     * @return Concrete shape and borrowed values, or an error describing the output.
     * @throws std::bad_alloc If building the result or its diagnostic runs out of memory.
     */
    template <typename T = float>
    [[nodiscard]] Result<TensorView<T>> GetTensor(std::string_view name = {}) const& {
        // Include the selected output when the tensor helper reports a type or device mismatch.
        const auto operation =
            name.empty() ? "Read ONNX output" : "Read ONNX output '" + std::string(name) + "'";
        return Detail::TryOperation(
            operation,
            ErrorCode::INVALID_OUTPUT,
            [&] {
                // The tensor helper checks that the value is on the CPU and matches T.
                const auto& output = RequireOutput(name);
                const auto  values = XOS::Onnx::GetTensorData<T>(output);
                return TensorView<T>{output.GetTensorTypeAndShapeInfo().GetShape(), values};
            },
            ErrorCode::INVALID_OUTPUT);
    }

    /**
     * @brief Disables borrowing a tensor view from a temporary result owner.
     * @tparam T Expected ONNX Runtime C++ element type.
     * @param name Output name.
     * @return No value. This overload is deleted.
     */
    template <typename T = float>
    Result<TensorView<T>> GetTensor(std::string_view name = {}) const&& = delete;

private:

    friend class InferenceRequest;

    /**
     * @brief Takes ownership of the output names and values from a successful request.
     * @param names Names in the same order as the values.
     * @param outputs Native values in result order.
     */
    InferenceOutputs(std::vector<std::string>&& names, std::vector<Ort::Value>&& outputs);

    /**
     * @brief Resolves the output requested by a typed query.
     * @param name Output name, or empty to select the single returned value.
     * @return Borrowed native output value.
     * @throws Detail::OperationError If the requested output is missing or ambiguous.
     */
    [[nodiscard]] const Ort::Value& RequireOutput(std::string_view name) const;

    /**
     * @brief Owned output names and native values, stored in matching order.
     */
    std::vector<std::string> names_;
    std::vector<Ort::Value>  outputs_;
};

}

#endif
