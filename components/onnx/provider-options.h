/**
 * @file provider-options.h
 * @brief Describes a candidate ONNX Runtime execution provider.
 */

#ifndef XOS_ONNX_PROVIDER_OPTIONS_H
#define XOS_ONNX_PROVIDER_OPTIONS_H

#include <string>
#include <unordered_map>

namespace XOS::Onnx {

/**
 * @brief Identifies a provider and preserves its upstream string-valued configuration.
 */
struct ProviderOptions {
    /**
     * @brief Canonical name from GetAvailableProviders, such as CoreMLExecutionProvider.
     */
    std::string name_;

    /**
     * @brief Provider-specific options. An empty map uses the provider defaults.
     */
    std::unordered_map<std::string, std::string> options_;
};

}

#endif
