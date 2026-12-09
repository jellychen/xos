/**
 * @file session.h
 * @brief Provides simple inference with native ONNX Runtime values and session access.
 */

#ifndef XOS_ONNX_SESSION_H
#define XOS_ONNX_SESSION_H

#include "float-tensor.h"
#include "model.h"
#include "session-options.h"

#include <onnxruntime_cxx_api.h>

#include <cstddef>
#include <filesystem>
#include <initializer_list>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace XOS::Onnx {

/**
 * @brief Lists execution providers compiled into the linked ONNX Runtime.
 * @return Canonical provider names. Individual sessions still need to initialize their providers.
 */
[[nodiscard]] std::vector<std::string> GetAvailableProviders();

/**
 * @brief Owns a reusable ONNX Runtime session and caches its input and output names.
 * @details Pass native ONNX Runtime values to support every input and output kind available
 *          in the linked runtime. Follow the active provider's concurrency constraints and
 *          serialize access when the provider requires it, including DirectML.
 */
class Session {
public:

    /**
     * @brief Takes ownership of a session created with native options, an environment or providers.
     * @param session Initialized native session to move into the wrapper.
     * @throws std::invalid_argument If the native session is empty.
     * @throws Ort::Exception If querying model names fails.
     */
    explicit Session(Ort::Session&& session);

    /**
     * @brief Opens a model file with a simple CPU or hardware choice.
     * @param path Native model path. External weights are resolved from its directory.
     * @param acceleration CPU, preferred hardware or required hardware.
     * @return The ready-to-use session or an actionable error.
     * @throws std::bad_alloc If storage cannot be allocated.
     */
    [[nodiscard]] static Result<Session> Open(
        const std::filesystem::path& path,
        AccelerationMode             acceleration = AccelerationMode::CPU);

    /**
     * @brief Opens a model file using explicit execution provider and optimizer settings.
     * @param path Native model path.
     * @param options Session configuration.
     * @return The ready-to-use session or an actionable error.
     * @throws std::bad_alloc If storage cannot be allocated.
     */
    [[nodiscard]] static Result<Session> Open(
        const std::filesystem::path& path,
        const SessionOptions&        options);

    /**
     * @brief Opens a self-contained in-memory model for inference.
     * @param bytes Borrowed ONNX or ORT bytes, for example from SerializeModel.
     * @param options Session configuration with CPU defaults.
     * @return The ready-to-use session or an error.
     * @throws std::bad_alloc If storage cannot be allocated.
     */
    [[nodiscard]] static Result<Session> OpenBytes(
        std::string_view      bytes,
        const SessionOptions& options = {});

    /**
     * @brief Opens a model stored in a buffer of binary bytes.
     * @param bytes Borrowed ONNX or ORT bytes, used only during initialization.
     * @param options Session configuration with CPU defaults.
     * @return The ready-to-use session or an error.
     * @throws std::bad_alloc If storage cannot be allocated.
     */
    [[nodiscard]] static Result<Session> OpenBytes(
        std::span<const std::byte> bytes,
        const SessionOptions&      options = {});

    /**
     * @brief Opens an owned protobuf with all required weights embedded.
     * @param model Model borrowed through session initialization.
     * @param options Session configuration with CPU defaults.
     * @return The ready-to-use session or an error.
     * @throws std::bad_alloc If storage cannot be allocated.
     */
    [[nodiscard]] static Result<Session> OpenModel(
        const Model&          model,
        const SessionOptions& options = {});

    /**
     * @brief Opens an ONNX or ORT model file and resolves relative external data.
     * @param path Native path to the model.
     * @param options Execution policy and session options.
     * @return An initialized session.
     * @throws std::exception If the path, options, model or requested providers are invalid.
     */
    [[nodiscard]] static Session FromFile(
        const std::filesystem::path& path,
        const SessionOptions&        options = {});

    /**
     * @brief Opens a self-contained ONNX or ORT model held in memory.
     * @param bytes Borrowed model data, used only for initialization.
     * @param options Execution policy and session options.
     * @return An initialized session.
     * @throws std::exception If the input, options, model or requested providers are invalid.
     */
    [[nodiscard]] static Session FromBytes(
        std::span<const std::byte> bytes,
        const SessionOptions&      options = {});

    /**
     * @brief Opens an in-memory model stored as a binary string.
     * @param bytes Borrowed binary data, such as the result of SerializeModel.
     * @param options Execution policy and session options.
     * @return An initialized session.
     * @throws std::exception If the input, options, model or requested providers are invalid.
     */
    [[nodiscard]] static Session FromBytes(
        std::string_view      bytes,
        const SessionOptions& options = {});

    /**
     * @brief Serializes a self-contained ONNX protobuf and opens it for inference.
     * @param model ONNX protobuf with any weights embedded.
     * @param options Execution policy and session options.
     * @return An initialized session.
     * @throws std::exception If serialization or initialization fails.
     */
    [[nodiscard]] static Session FromModel(const Model& model, const SessionOptions& options = {});

    /**
     * @brief Returns the ordered model input names.
     * @return Names borrowed until the session is moved or destroyed.
     */
    [[nodiscard]] const std::vector<std::string>& GetInputNames() const noexcept;

    /**
     * @brief Returns the ordered model output names.
     * @return Names borrowed until the session is moved or destroyed.
     */
    [[nodiscard]] const std::vector<std::string>& GetOutputNames() const noexcept;

    /**
     * @brief Reports the primary provider selected by the standard factories.
     * @return Borrowed canonical name, empty for a session created with native options.
     * @details Provider placement and physical device selection are determined by ONNX Runtime
     *          and the provider. Use profiling to inspect placement.
     */
    [[nodiscard]] std::string_view GetSelectedProvider() const noexcept;

    /**
     * @brief Reports candidate providers skipped or rejected during factory initialization.
     * @return Diagnostics borrowed until the session is moved or destroyed.
     */
    [[nodiscard]] const std::vector<std::string>& GetProviderErrors() const noexcept;

    /**
     * @brief Gets model metadata, including custom metadata fields.
     * @return An owning native metadata handle.
     * @throws Ort::Exception If metadata cannot be queried.
     */
    [[nodiscard]] Ort::ModelMetadata GetMetadata() const;

    /**
     * @brief Gets the type information for a model input.
     * @param index Zero-based index in GetInputNames.
     * @return An owning handle with native type, shape and symbolic dimension information.
     * @throws Ort::Exception If the index is invalid.
     */
    [[nodiscard]] Ort::TypeInfo GetInputTypeInfo(std::size_t index) const;

    /**
     * @brief Gets the type information for a model output.
     * @param index Zero-based index in GetOutputNames.
     * @return An owning handle with native type, shape and symbolic dimension information.
     * @throws Ort::Exception If the index is invalid.
     */
    [[nodiscard]] Ort::TypeInfo GetOutputTypeInfo(std::size_t index) const;

    /**
     * @brief Predicts with a model that has one float32 input and one float32 output.
     * @param values Input elements in row-major order, borrowed through inference.
     * @return Owned output values and shape, or an error describing the failed step.
     * @throws std::bad_alloc If storage cannot be allocated.
     * @details Uses the model's input shape and infers one dynamic dimension from the element
     *          count when unambiguous. Pass a shape explicitly for more dynamic inputs.
     */
    [[nodiscard]] Result<FloatTensor> Predict(std::span<const float> values);

    /**
     * @brief Predicts with inline float32 values and the model input shape.
     * @param values Input elements in row-major order.
     * @return Owned prediction or an error.
     * @throws std::bad_alloc If storage cannot be allocated.
     */
    [[nodiscard]] Result<FloatTensor> Predict(std::initializer_list<float> values);

    /**
     * @brief Predicts with an explicit shape for a float32 input.
     * @param values Input elements in row-major order, borrowed through inference.
     * @param shape Concrete dimensions. An empty shape describes a scalar.
     * @return Owned prediction or a type, shape or runtime error.
     * @throws std::bad_alloc If storage cannot be allocated.
     */
    [[nodiscard]] Result<FloatTensor> Predict(
        std::span<const float>        values,
        std::span<const std::int64_t> shape);

    /**
     * @brief Predicts with inline dimensions for a float32 input.
     * @param values Input elements in row-major order, borrowed through inference.
     * @param shape Concrete dimensions. An empty list describes a scalar.
     * @return Owned prediction or a type, shape or runtime error.
     * @throws std::bad_alloc If storage cannot be allocated.
     */
    [[nodiscard]] Result<FloatTensor> Predict(
        std::span<const float>              values,
        std::initializer_list<std::int64_t> shape);

    /**
     * @brief Runs inference with a single native value.
     * @param input Native input value, borrowed through inference.
     * @param options Optional native per-run settings.
     * @return Owned native outputs or an error.
     * @throws std::bad_alloc If storage cannot be allocated.
     */
    [[nodiscard]] Result<std::vector<Ort::Value>> TryRun(
        const Ort::Value&      input,
        const Ort::RunOptions& options = Ort::RunOptions{nullptr});

    /**
     * @brief Runs inference with inputs in model order.
     * @param inputs Native input values, borrowed through inference.
     * @param options Optional native per-run settings.
     * @return Owned native outputs or an error.
     * @throws std::bad_alloc If storage cannot be allocated.
     */
    [[nodiscard]] Result<std::vector<Ort::Value>> TryRun(
        std::span<const Ort::Value> inputs,
        const Ort::RunOptions&      options = Ort::RunOptions{nullptr});

    /**
     * @brief Runs inference using explicitly named inputs and optional output selection.
     * @param inputNames Names matching inputs in order.
     * @param inputs Native input values, borrowed through inference.
     * @param outputNames Selected outputs. Empty selects every model output.
     * @param options Optional native per-run settings.
     * @return Owned native outputs in the requested order, or an error.
     * @throws std::bad_alloc If storage cannot be allocated.
     */
    [[nodiscard]] Result<std::vector<Ort::Value>> TryRunNamed(
        std::span<const std::string_view> inputNames,
        std::span<const Ort::Value>       inputs,
        std::span<const std::string_view> outputNames = {},
        const Ort::RunOptions&            options     = Ort::RunOptions{nullptr});

    /**
     * @brief Runs a single-input model and returns outputs in model order.
     * @param input Borrowed native input value.
     * @param options Native per-run limits, logging and cancellation settings.
     * @return Owned native outputs.
     * @throws std::invalid_argument If the input is empty or the model expects another input count.
     * @throws Ort::Exception If inference fails.
     */
    [[nodiscard]] std::vector<Ort::Value> Run(
        const Ort::Value&      input,
        const Ort::RunOptions& options = Ort::RunOptions{nullptr});

    /**
     * @brief Runs inference with every input and output in model order.
     * @param inputs Borrowed values corresponding to GetInputNames.
     * @param options Native per-run settings.
     * @return Owned native outputs in GetOutputNames order.
     * @throws std::invalid_argument If a value is empty or the input count differs from the
     * model's.
     * @throws Ort::Exception If inference fails.
     */
    [[nodiscard]] std::vector<Ort::Value> Run(
        std::span<const Ort::Value> inputs,
        const Ort::RunOptions&      options = Ort::RunOptions{nullptr});

    /**
     * @brief Runs a named feed, including optional inputs and overridable initializers.
     * @param inputNames Names corresponding element by element to inputs.
     * @param inputs Borrowed native input values.
     * @param outputNames Requested outputs in caller order. Empty requests all model outputs.
     * @param options Native per-run settings.
     * @return Owned native outputs in the requested order.
     * @throws std::invalid_argument If a value is empty, a name contains a NUL or feed sizes
     * differ.
     * @throws Ort::Exception If inference fails.
     */
    [[nodiscard]] std::vector<Ort::Value> RunNamed(
        std::span<const std::string_view> inputNames,
        std::span<const Ort::Value>       inputs,
        std::span<const std::string_view> outputNames = {},
        const Ort::RunOptions&            options     = Ort::RunOptions{nullptr});

    /**
     * @brief Borrows the native session for I/O binding, async inference and other upstream APIs.
     * @return Access to the native session while this wrapper owns it.
     * @pre Keep the owned native handle intact and serialize mutations with wrapper calls.
     */
    [[nodiscard]] Ort::UnownedSession GetNativeSession() & noexcept;

private:

    /**
     * @brief Opens a session from exactly one model source.
     * @param path Non-null for a model file.
     * @param bytes Used when path is null.
     * @param options Provider selection and session settings.
     * @return An initialized session.
     * @throws std::exception If no permitted session opens or configuration is invalid.
     */
    [[nodiscard]] static Session Create(
        const std::filesystem::path* path,
        std::span<const std::byte>   bytes,
        const SessionOptions&        options);

    /**
     * @brief Validates the float32 prediction contract and runs synchronous inference.
     * @param values Input elements borrowed through the call.
     * @param shape Explicit dimensions when non-null, otherwise derive them from the model.
     * @return Owned prediction or a recoverable error.
     * @throws std::bad_alloc If storage cannot be allocated.
     */
    [[nodiscard]] Result<FloatTensor> PredictFloat(
        std::span<const float>               values,
        const std::span<const std::int64_t>* shape);

    /**
     * @brief Owning native session, cached model names and provider selection diagnostics.
     */
    Ort::Session             session_;
    std::vector<std::string> input_names_;
    std::vector<std::string> output_names_;
    std::string              selected_provider_;
    std::vector<std::string> provider_errors_;
};

}

#endif
