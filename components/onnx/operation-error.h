/**
 * @file operation-error.h
 * @brief Preserves ONNX error categories across throwing and result-returning APIs.
 */

#ifndef XOS_ONNX_OPERATION_ERROR_H
#define XOS_ONNX_OPERATION_ERROR_H

#include "error.h"

#if defined(XOS_ONNX_HAS_RUNTIME)
#include <onnxruntime_cxx_api.h>
#endif

#include <filesystem>
#include <new>
#include <stdexcept>
#include <string_view>
#include <system_error>
#include <type_traits>

namespace XOS::Onnx::Detail {

/**
 * @brief An internal error that remains compatible with std::runtime_error callers.
 */
class OperationError : public std::runtime_error {
public:

    /**
     * @brief Stores a specific failure category along with the diagnostic.
     * @param code Stable error category.
     * @param message Message describing the failure.
     */
    OperationError(ErrorCode code, const std::string& message)
        : std::runtime_error(message), code_(code) {
    }

    /**
     * @brief Returns the category carried by this error.
     * @return Stable error category.
     */
    [[nodiscard]] ErrorCode GetCode() const noexcept {
        return code_;
    }

private:

    /**
     * @brief Original category assigned at the point of failure.
     */
    ErrorCode code_;
};

#if defined(XOS_ONNX_HAS_RUNTIME)

/**
 * @brief Maps ONNX Runtime statuses that identify a model, path or argument error.
 * @param code Original upstream status.
 * @param fallback Category to use for general runtime errors in this operation.
 * @param invalidArgument Category for an upstream invalid argument status.
 * @return The closest stable category for the upstream status.
 */
inline ErrorCode
ClassifyRuntimeError(OrtErrorCode code, ErrorCode fallback, ErrorCode invalidArgument) noexcept {
    switch (code) {
    case ORT_NO_SUCHFILE:      return ErrorCode::FILE_NOT_FOUND;
    case ORT_INVALID_PROTOBUF:
    case ORT_INVALID_GRAPH:
    case ORT_NO_MODEL:         return ErrorCode::INVALID_MODEL;
    case ORT_INVALID_ARGUMENT: return invalidArgument;
    default:                   return fallback;
    }
}

#endif

/**
 * @brief Calls existing throwing code and reports a recoverable failure as a result.
 * @tparam Action Callable type producing the success value, including void.
 * @param operation Context added to the error.
 * @param fallback Category when the upstream exception only supplies a message.
 * @param action The synchronous operation to invoke.
 * @param invalidArgument Category when the operation rejects its arguments.
 * @return The owned value or a diagnostic retaining the original exception message.
 * @throws std::bad_alloc If allocating the operation data or the result fails.
 */
template <typename Action>
[[nodiscard]] auto TryOperation(
    std::string_view operation,
    ErrorCode        fallback,
    const Action&    action,
    ErrorCode        invalidArgument = ErrorCode::INVALID_ARGUMENT)
    -> Result<std::invoke_result_t<const Action&>> {
    using OperationResult = Result<std::invoke_result_t<const Action&>>;

    try {
        if constexpr (std::is_void_v<std::invoke_result_t<const Action&>>) {
            action();
            return OperationResult::Success();
        } else {
            return OperationResult::Success(action());
        }
    } catch (const std::bad_alloc&) {
        throw;
    } catch (const OperationError& error) {
        return OperationResult::Failure(
            Error{error.GetCode(), std::string(operation), error.what(), {}});
#if defined(XOS_ONNX_HAS_RUNTIME)
    } catch (const Ort::Exception& error) {
        const auto code = error.GetOrtErrorCode();
        return OperationResult::Failure(
            Error{
                ClassifyRuntimeError(code, fallback, invalidArgument),
                std::string(operation),
                error.what(),
                code});
#endif
    } catch (const std::filesystem::filesystem_error& error) {
        const auto code = error.code() == std::errc::no_such_file_or_directory
                              ? ErrorCode::FILE_NOT_FOUND
                              : ErrorCode::IO_ERROR;
        return OperationResult::Failure(Error{code, std::string(operation), error.what(), {}});
    } catch (const std::invalid_argument& error) {
        return OperationResult::Failure(
            Error{invalidArgument, std::string(operation), error.what(), {}});
    } catch (const std::exception& error) {
        return OperationResult::Failure(Error{fallback, std::string(operation), error.what(), {}});
    }
}

}

#endif
