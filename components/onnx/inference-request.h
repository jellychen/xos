/**
 * @file inference-request.h
 * @brief Collects named model inputs for a reusable inference call.
 */

#ifndef XOS_ONNX_INFERENCE_REQUEST_H
#define XOS_ONNX_INFERENCE_REQUEST_H

#include "inference-outputs.h"
#include "operation-error.h"
#include "tensor.h"

#include <cstdint>
#include <initializer_list>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <vector>

namespace XOS::Onnx {

class Session;

/**
 * @brief Owns named input values for one or more synchronous runs.
 * @details A request starts empty and binds to a session only during Run. Setting the same name
 *          replaces its value. Synchronize mutations with running the request, and follow the
 *          selected execution provider's concurrency requirements.
 */
class InferenceRequest {
public:

    /**
     * @brief Creates an empty request ready to receive inputs.
     */
    InferenceRequest() = default;

    /**
     * @brief Requests own native values and transfer them by moving.
     * @param other Source request.
     */
    InferenceRequest(const InferenceRequest& other) = delete;

    /**
     * @brief Moves the input bindings from another request.
     * @param other Source request.
     */
    InferenceRequest(InferenceRequest&& other) noexcept = default;

    /**
     * @brief Replaces this request with the input bindings from another request.
     * @param other Source request.
     * @return This request.
     */
    InferenceRequest& operator=(InferenceRequest&& other) noexcept = default;

    /**
     * @brief Sets or replaces a model input by taking ownership of its native value.
     * @param name Exact model input name.
     * @param value Native value to move into the request. Any externally borrowed data must
     *        outlive the binding and every run that uses it.
     * @return Success or an error. Existing inputs are preserved on failure.
     * @throws std::bad_alloc If storage cannot be allocated.
     */
    [[nodiscard]] Result<void> SetInput(std::string_view name, Ort::Value&& value);

    /**
     * @brief Copies contiguous numeric values into a CPU tensor and binds it by name.
     * @tparam T Element type of the tensor. The default is float32.
     * @param name Exact model input name.
     * @param shape Concrete dimensions. An empty shape is a scalar.
     * @param values Contiguous values borrowed through the call.
     * @return Success or an error. Existing inputs are preserved on failure.
     * @throws std::bad_alloc If storage cannot be allocated.
     */
    template <typename T = float>
    [[nodiscard]] Result<void> SetInput(
        std::string_view                         name,
        std::span<const std::int64_t>            shape,
        std::span<const std::type_identity_t<T>> values) {
        return Detail::TryOperation(
            "Set ONNX input '" + std::string(name) + "'",
            ErrorCode::INVALID_INPUT,
            [&] { StoreInput(name, MakeTensor<T>(shape, values)); },
            ErrorCode::INVALID_INPUT);
    }

    /**
     * @brief Binds contiguous values using inline dimensions.
     * @tparam T Element type of the tensor. The default is float32.
     * @param name Exact model input name.
     * @param shape Inline concrete dimensions.
     * @param values Contiguous values borrowed through the call.
     * @return Success or an error.
     * @throws std::bad_alloc If storage cannot be allocated.
     */
    template <typename T = float>
    [[nodiscard]] Result<void> SetInput(
        std::string_view                         name,
        std::initializer_list<std::int64_t>      shape,
        std::span<const std::type_identity_t<T>> values) {
        return SetInput<T>(name, std::span(shape.begin(), shape.size()), values);
    }

    /**
     * @brief Binds a small tensor using inline dimensions and values.
     * @tparam T Element type deduced from the values, or float32 for an empty list.
     * @param name Exact model input name.
     * @param shape Inline concrete dimensions.
     * @param values Inline values copied by this call.
     * @return Success or an error.
     * @throws std::bad_alloc If storage cannot be allocated.
     */
    template <typename T = float>
    [[nodiscard]] Result<void> SetInput(
        std::string_view                    name,
        std::initializer_list<std::int64_t> shape,
        std::initializer_list<T>            values) {
        return SetInput<T>(name, shape, std::span(values.begin(), values.size()));
    }

    /**
     * @brief Executes the named feeds and collects the selected outputs.
     * @param session Opened session borrowed through inference.
     * @param outputNames Outputs to return in caller order. An empty list selects all outputs.
     * @param options Optional native per-run settings.
     * @return A new owning result or an error with the inference diagnostic.
     * @throws std::bad_alloc If storage cannot be allocated.
     */
    [[nodiscard]] Result<InferenceOutputs> Run(
        Session&                          session,
        std::span<const std::string_view> outputNames = {},
        const Ort::RunOptions&            options     = Ort::RunOptions{nullptr}) const;

    /**
     * @brief Executes the request with inline output names.
     * @param session Opened session borrowed through inference.
     * @param outputNames Outputs to return. An empty list selects all outputs.
     * @param options Optional native per-run settings.
     * @return A new owning result or an error.
     * @throws std::bad_alloc If storage cannot be allocated.
     */
    [[nodiscard]] Result<InferenceOutputs> Run(
        Session&                                session,
        std::initializer_list<std::string_view> outputNames,
        const Ort::RunOptions&                  options = Ort::RunOptions{nullptr}) const;

private:

    /**
     * @brief Stores a checked native value in the named feed.
     * @param name Model input name.
     * @param value Native value to move into the request.
     * @throws std::invalid_argument If the name or value is invalid.
     * @throws std::bad_alloc If storage cannot be allocated.
     */
    void StoreInput(std::string_view name, Ort::Value&& value);

    /**
     * @brief Owned input names and native values in corresponding order.
     */
    std::vector<std::string> input_names_;
    std::vector<Ort::Value>  input_values_;
};

}

#endif
