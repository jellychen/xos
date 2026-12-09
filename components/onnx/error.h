/**
 * @file error.h
 * @brief Defines recoverable ONNX errors and the result type returned by convenience APIs.
 */

#ifndef XOS_ONNX_ERROR_H
#define XOS_ONNX_ERROR_H

#include "../../common/types/result.h"

#include <optional>
#include <string>

namespace XOS::Onnx {

/**
 * @brief Stable categories for handling a failed operation in code.
 */
enum class ErrorCode {
    /**
     * @brief A path, option or other API argument is invalid.
     */
    INVALID_ARGUMENT,

    /**
     * @brief The model file does not exist.
     */
    FILE_NOT_FOUND,

    /**
     * @brief Reading or writing a file failed.
     */
    IO_ERROR,

    /**
     * @brief A model could not be parsed, validated or prepared.
     */
    INVALID_MODEL,

    /**
     * @brief None of the required execution providers could initialize the model.
     */
    PROVIDER_UNAVAILABLE,

    /**
     * @brief Model inputs do not match the type, shape or names supplied by the caller.
     */
    INVALID_INPUT,

    /**
     * @brief Requested outputs or output values are incompatible with the API used.
     */
    INVALID_OUTPUT,

    /**
     * @brief The inference runtime reported a failure during initialization or execution.
     */
    RUNTIME_FAILURE,
};

/**
 * @brief Owns a printable diagnostic and optional upstream ONNX Runtime status code.
 */
struct Error {
    /**
     * @brief Stable category for branching on the failure.
     */
    ErrorCode code_;

    /**
     * @brief User-facing name of the failed operation.
     */
    std::string operation_;

    /**
     * @brief Explanation with the model, tensor or provider details when available.
     */
    std::string message_;

    /**
     * @brief Numeric OrtErrorCode when ONNX Runtime supplied the error.
     */
    std::optional<int> runtime_code_;

    /**
     * @brief Formats the context and message for display or logging.
     * @return Owned human-readable text.
     */
    [[nodiscard]] std::string GetDescription() const;
};

/**
 * @brief A successful value or an inspectable error. A void value represents successful completion.
 * @tparam T Type of the owned success value.
 */
template <typename T>
using Result = Common::Result<T, Error>;

}

#endif
