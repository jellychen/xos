/**
 * @file network-error.h
 * @brief Normalize missing networking capabilities across POSIX and Winsock.
 */

#ifndef XOS_LANHELLO_NETWORK_ERROR_H
#define XOS_LANHELLO_NETWORK_ERROR_H

#include "interface.h"

#include <system_error>

namespace XOS::LanHello::Detail {

/**
 * @brief Translate socket errors that callers handle uniformly across platforms.
 * @param code Native socket error or Windows IP Helper status.
 * @return Portable error when available, or the original system error.
 */
[[nodiscard]] inline std::error_code NetworkError(int code) noexcept {
#ifdef XOS_LANHELLO_WINSOCK
    switch (code) {
    case ERROR_CALL_NOT_IMPLEMENTED:
    case ERROR_NOT_SUPPORTED:
    case WSAVERNOTSUPPORTED:
    case WSAEOPNOTSUPP:
    case WSAEAFNOSUPPORT:
    case WSAEPROTONOSUPPORT:
    case WSAESOCKTNOSUPPORT:
    case WSAENOPROTOOPT:     return std::make_error_code(std::errc::operation_not_supported);
    case ERROR_ACCESS_DENIED:
    case WSAEACCES:          return std::make_error_code(std::errc::permission_denied);
    case WSAEADDRINUSE:      return std::make_error_code(std::errc::address_in_use);
    case WSAEADDRNOTAVAIL:   return std::make_error_code(std::errc::address_not_available);
    case WSAENETDOWN:        return std::make_error_code(std::errc::network_down);
    case WSAENETUNREACH:     return std::make_error_code(std::errc::network_unreachable);
    case WSAEHOSTUNREACH:    return std::make_error_code(std::errc::host_unreachable);
    case WSAENOTSOCK:        return std::make_error_code(std::errc::bad_file_descriptor);
    default:                 return {code, std::system_category()};
    }
#else
    const std::error_code error(code, std::generic_category());

    /*
     * Some systems assign different values to ENOTSUP and EOPNOTSUPP.
     */
    if (error == std::errc::not_supported || error == std::errc::address_family_not_supported ||
        error == std::errc::protocol_not_supported || error == std::errc::no_protocol_option ||
        error == std::errc::function_not_supported) {
        return std::make_error_code(std::errc::operation_not_supported);
    }
    return error;
#endif
}

/**
 * @brief Preserve a usable family's diagnostic if another family is unavailable.
 * @param current Failure retained across the interfaces tried so far, initially clear.
 * @param failure Error returned for this interface or address family.
 */
inline void RecordNetworkFailure(std::error_code& current, std::error_code failure) noexcept {
    if (!current || failure != std::errc::operation_not_supported) {
        current = failure;
    }
}

}  // namespace XOS::LanHello::Detail

#endif  // XOS_LANHELLO_NETWORK_ERROR_H
