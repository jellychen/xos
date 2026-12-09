/**
 * @file session.cc
 * @brief Opens and executes reusable inference sessions with explicit provider fallback.
 */

#include "session.h"
#include "execution-provider.h"
#include "file-path.h"
#include "operation-error.h"

#include <algorithm>
#include <stdexcept>
#include <utility>

namespace XOS::Onnx {

namespace {

/**
 * @brief Shares a Runtime environment across sessions created through the convenience API.
 * @return The process-wide environment. It outlives sessions constructed by the factories.
 * @throws Ort::Exception If initializing the runtime fails.
 */
const Ort::Env& GetEnvironment() {
    /**
     * @brief The native runtime environment and logging configuration.
     */
    static const Ort::Env kEnvironment(ORT_LOGGING_LEVEL_WARNING, "XOS.Onnx");
    return kEnvironment;
}

/**
 * @brief Checks whether a runtime error is intrinsic to the model source.
 * @param error Runtime exception from session initialization.
 * @return True when trying another execution provider cannot help.
 */
bool IsModelSourceError(const Ort::Exception& error) {
    switch (error.GetOrtErrorCode()) {
    case ORT_NO_SUCHFILE:
    case ORT_NO_MODEL:
    case ORT_INVALID_PROTOBUF:
    case ORT_INVALID_GRAPH:    return true;
    default:                   return false;
    }
}

/**
 * @brief Creates temporary NUL-terminated copies of user-provided value names.
 * @param names Names borrowed from the caller.
 * @return Owned strings suitable for the runtime API.
 * @throws std::invalid_argument If a name contains a NUL.
 */
std::vector<std::string> CopyNames(std::span<const std::string_view> names) {
    std::vector<std::string> copies;
    copies.reserve(names.size());
    for (const auto name : names) {
        if (name.find('\0') != std::string_view::npos) {
            throw std::invalid_argument("ONNX Runtime value name contains a NUL");
        }
        copies.emplace_back(name);
    }
    return copies;
}

/**
 * @brief Borrows the string storage as an array of Runtime name pointers.
 * @param names Backing strings, which must outlive the pointer array.
 * @return A contiguous pointer array for Ort::Session::Run.
 */
std::vector<const char*> GetNamePointers(const std::vector<std::string>& names) {
    std::vector<const char*> pointers;
    pointers.reserve(names.size());
    for (const auto& name : names) {
        pointers.push_back(name.c_str());
    }
    return pointers;
}

/**
 * @brief Submits an ordered array of names and values to the upstream C++ session API.
 * @param session Native inference session.
 * @param inputNames Terminated input names, in value order.
 * @param inputs Values borrowed through completion of the run.
 * @param outputNames Terminated output names, in requested order.
 * @param options Native run settings.
 * @return Owned outputs in the requested order.
 * @throws std::invalid_argument If an input lacks a native value.
 * @throws Ort::Exception If inference fails.
 */
std::vector<Ort::Value> RunSession(
    Ort::Session&                   session,
    const std::vector<std::string>& inputNames,
    std::span<const Ort::Value>     inputs,
    const std::vector<std::string>& outputNames,
    const Ort::RunOptions&          options) {
    // An omitted optional input is expressed by leaving its name out of the feed.
    for (const auto& input : inputs) {
        if (static_cast<const OrtValue*>(input) == nullptr) {
            throw std::invalid_argument("ONNX Runtime input has no native value");
        }
    }

    // The Runtime borrows these name pointers for the synchronous call.
    const auto inputPointers  = GetNamePointers(inputNames);
    const auto outputPointers = GetNamePointers(outputNames);
    return session.Run(
        options,
        inputPointers.data(),
        inputs.data(),
        inputs.size(),
        outputPointers.data(),
        outputPointers.size());
}

}

/**
 * @brief Takes ownership of an initialized native session and reads its input and output names.
 * @param session Initialized native handle.
 * @throws std::exception If the session is empty or model metadata cannot be queried.
 */
Session::Session(Ort::Session&& session) : session_(std::move(session)) {
    if (static_cast<OrtSession*>(session_) == nullptr) {
        throw std::invalid_argument("Cannot wrap an empty ONNX Runtime session");
    }
    input_names_  = session_.GetInputNames();
    output_names_ = session_.GetOutputNames();
}

/**
 * @brief Opens a model file from a single acceleration choice.
 * @param path Native model path.
 * @param acceleration Provider selection and fallback policy.
 * @return An initialized session or an error.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
Result<Session> Session::Open(const std::filesystem::path& path, AccelerationMode acceleration) {
    SessionOptions options;
    options.acceleration_ = acceleration;
    return Open(path, options);
}

/**
 * @brief Opens a model from disk and captures initialization errors.
 * @param path Native model path.
 * @param options Provider and session configuration.
 * @return An initialized session or an error.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
Result<Session> Session::Open(const std::filesystem::path& path, const SessionOptions& options) {
    return Detail::TryOperation(
        "Open model file", ErrorCode::RUNTIME_FAILURE, [&] { return FromFile(path, options); });
}

/**
 * @brief Opens a binary string using the common in-memory session factory.
 * @param bytes Borrowed model data including any embedded NULs.
 * @param options Provider and session configuration.
 * @return An initialized session or an error.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
Result<Session> Session::OpenBytes(std::string_view bytes, const SessionOptions& options) {
    return OpenBytes(std::as_bytes(std::span(bytes)), options);
}

/**
 * @brief Opens a binary byte buffer and captures initialization errors.
 * @param bytes Borrowed self-contained model.
 * @param options Provider and session configuration.
 * @return An initialized session or an error.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
Result<Session> Session::OpenBytes(
    std::span<const std::byte> bytes,
    const SessionOptions&      options) {
    return Detail::TryOperation(
        "Open model bytes", ErrorCode::RUNTIME_FAILURE, [&] { return FromBytes(bytes, options); });
}

/**
 * @brief Opens a protobuf for inference and reports serialization or runtime failures.
 * @param model Self-contained ONNX protobuf.
 * @param options Provider and session configuration.
 * @return An initialized session or an error.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
Result<Session> Session::OpenModel(const Model& model, const SessionOptions& options) {
    return Detail::TryOperation(
        "Open ONNX graph", ErrorCode::RUNTIME_FAILURE, [&] { return FromModel(model, options); });
}

/**
 * @brief Opens an on-disk model using the native path type.
 * @param path Location of the model and base path for external data.
 * @param options Requested runtime options.
 * @return An owning session.
 * @throws std::exception If configuration or initialization fails.
 */
Session Session::FromFile(const std::filesystem::path& path, const SessionOptions& options) {
    Detail::ValidateFilePath(path);
    return Create(&path, {}, options);
}

/**
 * @brief Opens an in-memory model and rejects empty model data before calling the runtime.
 * @param bytes Borrowed binary data.
 * @param options Requested runtime options.
 * @return An owning session.
 * @throws std::exception If configuration or initialization fails.
 */
Session Session::FromBytes(std::span<const std::byte> bytes, const SessionOptions& options) {
    if (bytes.empty()) {
        throw std::invalid_argument("ONNX Runtime model data is empty");
    }
    return Create(nullptr, bytes, options);
}

/**
 * @brief Borrows the bytes of a binary string for model initialization.
 * @param bytes Binary model contents.
 * @param options Requested runtime options.
 * @return An owning session.
 * @throws std::exception If configuration or initialization fails.
 */
Session Session::FromBytes(std::string_view bytes, const SessionOptions& options) {
    return FromBytes(std::as_bytes(std::span(bytes)), options);
}

/**
 * @brief Opens an in-memory protobuf using temporary serialized model data.
 * @param model Source ONNX protobuf.
 * @param options Requested runtime options.
 * @return An owning session.
 * @throws std::exception If serialization or initialization fails.
 */
Session Session::FromModel(const Model& model, const SessionOptions& options) {
    return FromBytes(SerializeModel(model), options);
}

/**
 * @brief Returns cached input names.
 * @return Names in model order, borrowed from this session.
 */
const std::vector<std::string>& Session::GetInputNames() const noexcept {
    return input_names_;
}

/**
 * @brief Returns cached output names.
 * @return Names in model order, borrowed from this session.
 */
const std::vector<std::string>& Session::GetOutputNames() const noexcept {
    return output_names_;
}

/**
 * @brief Reports which provider the convenience factory selected.
 * @return The canonical provider name, or an empty view for a native session.
 */
std::string_view Session::GetSelectedProvider() const noexcept {
    return selected_provider_;
}

/**
 * @brief Reports candidate failures observed while constructing the session.
 * @return The borrowed diagnostic list in attempt order.
 */
const std::vector<std::string>& Session::GetProviderErrors() const noexcept {
    return provider_errors_;
}

/**
 * @brief Queries model metadata using the native API.
 * @return An owning metadata handle.
 * @throws Ort::Exception If the metadata query fails.
 */
Ort::ModelMetadata Session::GetMetadata() const {
    return session_.GetModelMetadata();
}

/**
 * @brief Queries model input type information.
 * @param index Input index in model order.
 * @return An owning type information handle.
 * @throws Ort::Exception If the input cannot be queried.
 */
Ort::TypeInfo Session::GetInputTypeInfo(std::size_t index) const {
    return session_.GetInputTypeInfo(index);
}

/**
 * @brief Queries model output type information.
 * @param index Output index in model order.
 * @return An owning type information handle.
 * @throws Ort::Exception If the output cannot be queried.
 */
Ort::TypeInfo Session::GetOutputTypeInfo(std::size_t index) const {
    return session_.GetOutputTypeInfo(index);
}

/**
 * @brief Runs inference for a single native value and captures recoverable errors.
 * @param input Native input value borrowed through inference.
 * @param options Native per-run options.
 * @return Native outputs or an error.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
Result<std::vector<Ort::Value>> Session::TryRun(
    const Ort::Value&      input,
    const Ort::RunOptions& options) {
    return TryRun(std::span<const Ort::Value>(&input, 1), options);
}

/**
 * @brief Runs ordered inference and preserves runtime diagnostics.
 * @param inputs Borrowed native values in model order.
 * @param options Native per-run options.
 * @return Native outputs or an error.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
Result<std::vector<Ort::Value>> Session::TryRun(
    std::span<const Ort::Value> inputs,
    const Ort::RunOptions&      options) {
    return Detail::TryOperation(
        "Run ONNX inference",
        ErrorCode::RUNTIME_FAILURE,
        [&] { return Run(inputs, options); },
        ErrorCode::INVALID_INPUT);
}

/**
 * @brief Checks selected outputs and runs the named native feed.
 * @param inputNames Names in feed order.
 * @param inputs Borrowed native values in feed order.
 * @param outputNames Requested output names. Empty selects all outputs.
 * @param options Native per-run options.
 * @return Owned outputs or an error.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
Result<std::vector<Ort::Value>> Session::TryRunNamed(
    std::span<const std::string_view> inputNames,
    std::span<const Ort::Value>       inputs,
    std::span<const std::string_view> outputNames,
    const Ort::RunOptions&            options) {
    return Detail::TryOperation(
        "Run named ONNX inference",
        ErrorCode::RUNTIME_FAILURE,
        [&] {
            // Validate outputs before running inference.
            for (const auto name : outputNames) {
                if (std::ranges::find(output_names_, name) == output_names_.end()) {
                    throw Detail::OperationError(
                        ErrorCode::INVALID_OUTPUT, "Unknown model output: " + std::string(name));
                }
            }
            return RunNamed(inputNames, inputs, outputNames, options);
        },
        ErrorCode::INVALID_INPUT);
}

/**
 * @brief Adapts a single input without transferring ownership.
 * @param input Single borrowed input.
 * @param options Native per-run settings.
 * @return Owned native outputs.
 * @throws std::exception If the model expects a different input count or inference fails.
 */
std::vector<Ort::Value> Session::Run(const Ort::Value& input, const Ort::RunOptions& options) {
    return Run(std::span<const Ort::Value>(&input, 1), options);
}

/**
 * @brief Runs inference with cached names in model order.
 * @param inputs Values corresponding to all model inputs.
 * @param options Native per-run settings.
 * @return Owned native outputs in model order.
 * @throws std::exception If the feed count differs from model inputs or inference fails.
 */
std::vector<Ort::Value> Session::Run(
    std::span<const Ort::Value> inputs,
    const Ort::RunOptions&      options) {
    if (inputs.size() != input_names_.size()) {
        throw std::invalid_argument(
            "Model expects " + std::to_string(input_names_.size()) + " input values, received " +
            std::to_string(inputs.size()));
    }
    return RunSession(session_, input_names_, inputs, output_names_, options);
}

/**
 * @brief Runs inference with a caller-selected mapping of inputs and outputs.
 * @param inputNames Borrowed names in feed order.
 * @param inputs Borrowed values in feed order.
 * @param outputNames Borrowed requested output names, empty for all outputs.
 * @param options Native per-run settings.
 * @return Owned outputs in requested order.
 * @throws std::exception If the feed, names or inference run are invalid.
 */
std::vector<Ort::Value> Session::RunNamed(
    std::span<const std::string_view> inputNames,
    std::span<const Ort::Value>       inputs,
    std::span<const std::string_view> outputNames,
    const Ort::RunOptions&            options) {
    if (inputNames.size() != inputs.size()) {
        throw std::invalid_argument("ONNX Runtime input names and values must have the same count");
    }

    const auto names = CopyNames(inputNames);
    if (outputNames.empty()) {
        return RunSession(session_, names, inputs, output_names_, options);
    }
    return RunSession(session_, names, inputs, CopyNames(outputNames), options);
}

/**
 * @brief Adapts the owned session to an upstream non-owning handle.
 * @return Borrowed access to the native session.
 */
Ort::UnownedSession Session::GetNativeSession() & noexcept {
    return session_.GetUnowned();
}

/**
 * @brief Builds a fresh native session for each permitted provider attempt.
 * @param path Native model path when the source is a file.
 * @param bytes Model bytes when the source is in memory.
 * @param options Execution policy and runtime settings.
 * @return An initialized session with provider selection diagnostics.
 * @throws std::exception If configuration, the model or all permitted providers fail.
 */
Session Session::Create(
    const std::filesystem::path* path,
    std::span<const std::byte>   bytes,
    const SessionOptions&        options) {
    Detail::ValidateSessionOptions(options);

    // Use the same source and environment for all attempts, with a fresh options clone per EP.
    const auto& environment = GetEnvironment();
    const auto  baseOptions = Detail::MakeSessionOptions(options);
    const auto  open        = [&](const Ort::SessionOptions& native) {
        if (path != nullptr) {
            return Ort::Session(environment, path->c_str(), native);
        }
        return Ort::Session(environment, bytes.data(), bytes.size(), native);
    };

    std::vector<std::string> errors;
    if (options.acceleration_ != AccelerationMode::CPU) {
        const auto  available = GetAvailableProviders();
        const auto& candidates =
            options.providers_.empty() ? Detail::GetDefaultProviders() : options.providers_;

        for (const auto& provider : candidates) {
            // Report unavailable explicit requests. Missing automatic candidates are routine.
            if (std::ranges::find(available, provider.name_) == available.end()) {
                if (!options.providers_.empty()) {
                    errors.push_back(provider.name_ + " is unavailable in this ONNX Runtime");
                }
                continue;
            }

            try {
                auto native = baseOptions.Clone();
                Detail::AppendProvider(native, provider);
                Session session(open(native));
                session.selected_provider_ = provider.name_;
                session.provider_errors_   = std::move(errors);
                return session;
            } catch (const Ort::Exception& error) {
                // Model loading or graph errors are independent of provider availability.
                if (IsModelSourceError(error)) {
                    throw;
                }
                errors.push_back(provider.name_ + ": " + error.what());
            }
        }

        if (options.acceleration_ == AccelerationMode::REQUIRE_HARDWARE) {
            std::string message =
                "No requested ONNX Runtime accelerator could initialize the model";
            for (const auto& error : errors) {
                message += "\n" + error;
            }
            throw Detail::OperationError(ErrorCode::PROVIDER_UNAVAILABLE, message);
        }
    }

    Session session(open(baseOptions));
    session.selected_provider_ = Detail::kCpuProvider;
    session.provider_errors_   = std::move(errors);
    return session;
}

}
