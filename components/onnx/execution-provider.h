/**
 * @file execution-provider.h
 * @brief Declares internal ONNX Runtime provider selection helpers.
 */

#ifndef XOS_ONNX_EXECUTION_PROVIDER_H
#define XOS_ONNX_EXECUTION_PROVIDER_H

#include "session-options.h"

namespace XOS::Onnx::Detail {

/**
 * @brief Canonical name of ONNX Runtime's CPU execution provider.
 */
inline constexpr char kCpuProvider[] = "CPUExecutionProvider";

/**
 * @brief Supplies the known default hardware candidates in priority order.
 * @return Default provider configurations. The caller filters by availability.
 */
[[nodiscard]] const std::vector<ProviderOptions>& GetDefaultProviders();

/**
 * @brief Validates options before creating any runtime session.
 * @param options User-selected session settings.
 * @throws std::invalid_argument If thread counts, provider names or options are invalid.
 */
void ValidateSessionOptions(const SessionOptions& options);

/**
 * @brief Creates native options shared by every candidate and the CPU session.
 * @param options Validated session settings.
 * @return A new options handle.
 * @throws Ort::Exception If applying a runtime setting fails.
 */
[[nodiscard]] Ort::SessionOptions MakeSessionOptions(const SessionOptions& options);

/**
 * @brief Appends one execution provider with the corresponding upstream API.
 * @param sessionOptions Native options to extend.
 * @param provider Provider configuration with a canonical name.
 * @throws Ort::Exception If the provider cannot be registered.
 */
void AppendProvider(Ort::SessionOptions& sessionOptions, const ProviderOptions& provider);

}

#endif
