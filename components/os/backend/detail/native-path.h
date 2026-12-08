/**
 * @file native-path.h
 * @brief Shares validation and conversion for native path operations.
 */

#ifndef NXR_OS_BACKEND_DETAIL_NATIVE_PATH_H
#define NXR_OS_BACKEND_DETAIL_NATIVE_PATH_H

#include "result.h"

#include "common/files/util.h"
#include "common/path/detail.h"

namespace XOS::OS::Detail {

/**
 * @brief Convert and validate a path before dispatching a native filesystem operation.
 * @tparam T Owned result payload.
 * @tparam Operation Callable accepting a borrowed native path.
 * @param path Borrowed native path or platform path text.
 * @param operation Operation to dispatch.
 * @return Native operation result, invalid path, or an unsupported error.
 */
template <class T, class Operation>
Result<T> WithPath(
    [[maybe_unused]] XOS::Common::Path::PathView path,
    [[maybe_unused]] Operation&&            operation) {
#ifdef NXR_OS_HAS_NATIVE
    try {
        std::filesystem::path scratch;
        const auto&           native = XOS::Common::Path::Detail::BorrowNative(path, scratch);
        if (!XOS::Common::IsValidFilePath(native)) {
            return Result<T>::Failure(std::make_error_code(
                native.empty() ? std::errc::no_such_file_or_directory
                               : std::errc::invalid_argument));
        }
        return operation(native);
    } catch (const std::system_error& error) {
        return Result<T>::Failure(error.code());
    }
#else
    return Unsupported<T>();
#endif
}

/**
 * @brief Validate and borrow two native paths for one filesystem operation.
 * @tparam Operation Callable accepting the two native paths in order.
 * @param first First borrowed path.
 * @param second Second borrowed path.
 * @param operation Operation accepting both native paths.
 * @return Success or an error.
 */
template <class Operation>
Result<void>
WithPaths(XOS::Common::Path::PathView first, XOS::Common::Path::PathView second, Operation&& operation) {
    return WithPath<void>(first, [&](const auto& from) {
        return WithPath<void>(second, [&](const auto& to) { return operation(from, to); });
    });
}

}  // namespace XOS::OS::Detail

#endif  // NXR_OS_BACKEND_DETAIL_NATIVE_PATH_H
