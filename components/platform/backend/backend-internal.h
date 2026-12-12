/**
 * @file backend-internal.h
 * @brief Declares shared platform backend validation and error conversions.
 */

#ifndef NXR_PLATFORM_BACKEND_INTERNAL_H
#define NXR_PLATFORM_BACKEND_INTERNAL_H

#include "backend.h"
#include "common/strings/utf8.h"

#include <exception>
#include <new>
#include <system_error>
#include <utility>

namespace XOS::Platform::Internal {

/**
 * @brief Checks a native path without requiring filesystem queries in a WASI guest.
 * @param path Caller-supplied path.
 * @return True when the path begins at the native filesystem root.
 */
[[nodiscard]] inline bool IsAbsolutePath(const std::filesystem::path& path) noexcept {
#if defined(__wasi__)
    return path.native().starts_with('/');
#else
    return path.is_absolute();
#endif
}

#if defined(__wasi__) || defined(__EMSCRIPTEN__)
/**
 * @brief Checks whether a guest directory is visible to the WebAssembly process.
 * @param path Guest directory supplied by the host environment.
 * @return The owned absolute path or a host access or availability error.
 */
[[nodiscard]] Result<std::filesystem::path> CheckGuestDirectory(std::filesystem::path path);
#endif

/**
 * @brief Builds the common error for operations without an implementation.
 * @return An unsupported operation error with a portable diagnostic.
 */
[[nodiscard]] inline Error Unsupported() {
    return {ErrorCode::UNSUPPORTED, "This operation is unsupported on this platform"};
}

/**
 * @brief Builds the common error for a missing or unusable platform service.
 * @param message Diagnostic text describing the unavailable resource.
 * @return An unavailable error that owns the diagnostic.
 */
[[nodiscard]] inline Error Unavailable(std::string message) {
    return {ErrorCode::UNAVAILABLE, std::move(message)};
}

/**
 * @brief Validates UTF-8 text before passing it to a native user-facing API.
 * @param text Text that may be empty but must have no embedded null bytes.
 * @return True when native APIs can read the complete string as UTF-8.
 */
[[nodiscard]] inline bool ValidNativeText(std::string_view text) noexcept {
    return text.find('\0') == std::string_view::npos && XOS::Common::IsValidUtf8(text);
}

/**
 * @brief Checks whether the portable API defines the requested directory kind.
 * @param directory Directory kind supplied by the caller.
 * @return True for a defined directory kind.
 */
[[nodiscard]] inline bool KnownDirectory(Directory directory) noexcept {
    switch (directory) {
    case Directory::TEMPORARY:
    case Directory::CACHE:
    case Directory::CONFIGURATION:
    case Directory::DATA:
    case Directory::HOME:
    case Directory::DOWNLOADS:
    case Directory::DESKTOP:
    case Directory::DOCUMENTS:
    case Directory::PICTURES:
    case Directory::MUSIC:
    case Directory::VIDEOS:
    case Directory::PUBLIC_SHARE:
    case Directory::TEMPLATES:
    case Directory::LOCAL_APP_DATA:
    case Directory::ROAMING_APP_DATA:
    case Directory::SHARED_APP_DATA:
    case Directory::STATE:
    case Directory::RUNTIME:          return true;
    }
    return false;
}

/**
 * @brief Maps a platform failure to the service's current availability.
 * @param error Failure reported by the native operation.
 * @return Whether the operation is unavailable, unsupported or requires authorization.
 */
[[nodiscard]] inline Availability ErrorAvailability(const Error& error) noexcept {
    switch (error.code_) {
    case ErrorCode::PERMISSION_DENIED: return Availability::AUTHORIZATION_REQUIRED;
    case ErrorCode::UNSUPPORTED:       return Availability::UNSUPPORTED;
    default:                           return Availability::UNAVAILABLE;
    }
}

/**
 * @brief Validates an application identifier before it is used in platform storage or startup
 * registrations.
 * @param id Identifier to inspect, limited to 120 ASCII letters, digits, dots, underscores and
 * hyphens.
 * @return True if the identifier is nonempty, uses only accepted characters and has no leading or
 * trailing dot.
 */
[[nodiscard]] inline bool ValidApplicationId(std::string_view id) {
    return !id.empty() && id.size() <= 120 && id.front() != '.' && id.back() != '.' &&
           id.find_first_not_of(
               "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789._-") ==
               std::string_view::npos;
}

/**
 * @brief Maps a filesystem failure to the portable error categories.
 * @param code Native filesystem error to classify.
 * @return An error carrying the portable category and the native diagnostic.
 */
[[nodiscard]] Error FileError(const std::error_code& code);

/**
 * @brief Runs a native operation whose result can carry a portable backend error.
 * @tparam Call Operation returning a Result or ActionResult.
 * @param call Operation to execute.
 * @return The native result or a categorized exception from the provider.
 */
template <class Call>
[[nodiscard]] auto GuardNativeResult(Call&& call) -> decltype(std::forward<Call>(call)()) {
#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
    try {
#endif
        return std::forward<Call>(call)();
#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
    } catch (const std::bad_alloc&) {
        return Error{ErrorCode::RESOURCE_EXHAUSTED, "Out of memory"};
    } catch (const std::system_error& error) {
        return FileError(error.code());
    } catch (const std::exception& error) {
        return Error{ErrorCode::SYSTEM_ERROR, error.what()};
    } catch (...) {
        return Error{ErrorCode::SYSTEM_ERROR, "The system provider failed"};
    }
#endif
}

/**
 * @brief Invokes an optional native function without changing the ownership of its arguments.
 * @tparam T Successful result type.
 * @tparam Parameters Types accepted by the native function.
 * @tparam Arguments Types supplied by the caller.
 * @param provider Function chosen by the target backend, or null when unsupported.
 * @param arguments Values forwarded to the provider.
 * @return The native result or a portable error.
 */
template <class T, class... Parameters, class... Arguments>
[[nodiscard]] Result<T> InvokeNative(
    Result<T> (*provider)(Parameters...),
    Arguments&&... arguments) {
    if (!provider) {
        return Unsupported();
    }
    return GuardNativeResult([&] { return provider(std::forward<Arguments>(arguments)...); });
}

}  // namespace XOS::Platform::Internal

#endif  // NXR_PLATFORM_BACKEND_INTERNAL_H
