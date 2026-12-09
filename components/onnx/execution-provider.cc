/**
 * @file execution-provider.cc
 * @brief Applies runtime options and registers hardware execution providers.
 */

#include "execution-provider.h"

#include <onnxruntime_session_options_config_keys.h>

#if defined(_WIN32) && __has_include(<dml_provider_factory.h>) && __has_include(<DirectML.h>)
#include <dml_provider_factory.h>
#define XOS_ONNX_HAS_DIRECTML_API 1
#endif

#include <charconv>
#include <memory>
#include <stdexcept>

namespace XOS::Onnx {

namespace {

/**
 * @brief Registers CUDA or TensorRT using native string-valued provider options.
 * @param sessionOptions Native session settings to extend.
 * @param provider Provider name and upstream key/value options.
 * @param create Allocates the native options type.
 * @param update Applies matching arrays of option keys and values.
 * @param release Releases the native options type.
 * @param append Adds the configured provider to the native session options.
 * @throws Ort::Exception If the provider cannot be configured or appended.
 */
template <typename Options, typename Create, typename Update, typename Release, typename Append>
void AppendNvidiaProvider(
    Ort::SessionOptions&   sessionOptions,
    const ProviderOptions& provider,
    Create                 create,
    Update                 update,
    Release                release,
    Append                 append) {
    // Keep the provider options alive until ONNX Runtime copies the settings.
    Options* raw = nullptr;
    Ort::ThrowOnError(create(&raw));
    const std::unique_ptr<Options, Release> settings(raw, release);

    if (!provider.options_.empty()) {
        // Both arrays borrow strings from the original options map through registration.
        std::vector<const char*> keys;
        std::vector<const char*> values;
        keys.reserve(provider.options_.size());
        values.reserve(provider.options_.size());
        for (const auto& [key, value] : provider.options_) {
            keys.push_back(key.c_str());
            values.push_back(value.c_str());
        }
        Ort::ThrowOnError(update(settings.get(), keys.data(), values.data(), keys.size()));
    }
    Ort::ThrowOnError(append(sessionOptions, settings.get()));
}

#if defined(XOS_ONNX_HAS_DIRECTML_API)

/**
 * @brief Registers DirectML through its provider API and applies its session constraints.
 * @param sessionOptions Native session settings to extend.
 * @param provider Optional device_id index into the available DXGI adapters.
 * @throws Ort::Exception If configuration or registration fails.
 */
void AppendDirectMl(Ort::SessionOptions& sessionOptions, const ProviderOptions& provider) {
    // The default adapter is index zero. Reject unknown options instead of ignoring them.
    int deviceId = 0;
    if (!provider.options_.empty()) {
        const auto device = provider.options_.find("device_id");
        if (provider.options_.size() != 1 || device == provider.options_.end()) {
            throw Ort::Exception("DirectML expects an optional device_id", ORT_INVALID_ARGUMENT);
        }
        const auto& value = device->second;
        const auto  end   = value.data() + value.size();
        const auto  parse = std::from_chars(value.data(), end, deviceId);
        if (parse.ec != std::errc{} || parse.ptr != end || deviceId < 0) {
            throw Ort::Exception("Invalid DirectML device_id", ORT_INVALID_ARGUMENT);
        }
    }

    // The DirectML provider requires sequential execution and no memory-pattern optimization.
    sessionOptions.DisableMemPattern().SetExecutionMode(ORT_SEQUENTIAL);
    const void* api = nullptr;
    Ort::ThrowOnError(Ort::GetApi().GetExecutionProviderApi("DML", ORT_API_VERSION, &api));
    Ort::ThrowOnError(
        static_cast<const OrtDmlApi*>(api)->SessionOptionsAppendExecutionProvider_DML(
            sessionOptions, deviceId));
}

#endif

}

/**
 * @brief Queries provider support from the linked runtime.
 * @return Canonical provider names.
 * @throws Ort::Exception If the runtime cannot enumerate providers.
 */
std::vector<std::string> GetAvailableProviders() {
    return Ort::GetAvailableProviders();
}

namespace Detail {

/**
 * @brief Provides hardware candidates that can be initialized with default options.
 * @return The shared list in attempt order.
 */
const std::vector<ProviderOptions>& GetDefaultProviders() {
    /**
     * @brief Provider order when automatic hardware selection is requested.
     */
    static const std::vector<ProviderOptions> kProviders{
        {"CoreMLExecutionProvider", {}},
        {  "CUDAExecutionProvider", {}},
        {   "DmlExecutionProvider", {}},
        {"WebGpuExecutionProvider", {}},
    };
    return kProviders;
}

/**
 * @brief Checks policy and validates the strings passed to native provider APIs.
 * @param options Requested session settings.
 * @throws std::invalid_argument If an option violates the session policy or native contract.
 */
void ValidateSessionOptions(const SessionOptions& options) {
    if (options.intra_op_threads_ < 0) {
        throw std::invalid_argument("ONNX Runtime intra-op thread count must be nonnegative");
    }

    switch (options.acceleration_) {
    case AccelerationMode::CPU:
        if (!options.providers_.empty()) {
            throw std::invalid_argument("CPU execution cannot specify accelerator candidates");
        }
        return;
    case AccelerationMode::PREFER_HARDWARE:
    case AccelerationMode::REQUIRE_HARDWARE: break;
    default:                                 throw std::invalid_argument("Unknown ONNX Runtime execution mode");
    }

    // C provider APIs read terminated strings. Validate all candidates before retrying any.
    for (const auto& provider : options.providers_) {
        if (provider.name_.empty() || provider.name_.find('\0') != std::string::npos ||
            provider.name_ == kCpuProvider) {
            throw std::invalid_argument("Expected a non-CPU canonical execution provider name");
        }
        for (const auto& [key, value] : provider.options_) {
            if (key.empty() || key.find('\0') != std::string::npos ||
                value.find('\0') != std::string::npos) {
                throw std::invalid_argument("Invalid ONNX Runtime provider option key or value");
            }
        }
    }
}

/**
 * @brief Builds the common options before a provider is appended.
 * @param options Validated session settings.
 * @return Owning Runtime options with thread count and optimization level applied.
 * @throws Ort::Exception If applying a setting fails.
 */
Ort::SessionOptions MakeSessionOptions(const SessionOptions& options) {
    Ort::SessionOptions native;
    native.SetIntraOpNumThreads(options.intra_op_threads_);
    native.SetGraphOptimizationLevel(options.optimization_);
    if (options.acceleration_ == AccelerationMode::REQUIRE_HARDWARE) {
        native.AddConfigEntry(kOrtSessionOptionsDisableCPUEPFallback, "1");
    }
    return native;
}

/**
 * @brief Configures the named provider using the registration API exported by the runtime.
 * @param sessionOptions Native session settings to extend.
 * @param provider Provider name and provider-specific options.
 * @throws Ort::Exception If the runtime rejects registration or the settings.
 */
void AppendProvider(Ort::SessionOptions& sessionOptions, const ProviderOptions& provider) {
    const auto& api = Ort::GetApi();
    if (provider.name_ == "CUDAExecutionProvider") {
        AppendNvidiaProvider<OrtCUDAProviderOptionsV2>(
            sessionOptions,
            provider,
            api.CreateCUDAProviderOptions,
            api.UpdateCUDAProviderOptions,
            api.ReleaseCUDAProviderOptions,
            api.SessionOptionsAppendExecutionProvider_CUDA_V2);
    } else if (provider.name_ == "TensorrtExecutionProvider") {
        AppendNvidiaProvider<OrtTensorRTProviderOptionsV2>(
            sessionOptions,
            provider,
            api.CreateTensorRTProviderOptions,
            api.UpdateTensorRTProviderOptions,
            api.ReleaseTensorRTProviderOptions,
            api.SessionOptionsAppendExecutionProvider_TensorRT_V2);
    } else if (provider.name_ == "OpenVINOExecutionProvider") {
        sessionOptions.AppendExecutionProvider_OpenVINO_V2(provider.options_);
    } else if (provider.name_ == "DmlExecutionProvider") {
#if defined(XOS_ONNX_HAS_DIRECTML_API)
        AppendDirectMl(sessionOptions, provider);
#else
        throw Ort::Exception("DirectML provider SDK headers are unavailable", ORT_NOT_IMPLEMENTED);
#endif
    } else {
        // The generic API accepts canonical names for CoreML, QNN and other built-in providers.
        sessionOptions.AppendExecutionProvider(provider.name_, provider.options_);
    }
}

}

}
