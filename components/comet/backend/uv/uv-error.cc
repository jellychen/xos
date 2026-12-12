/**
 * @file uv-error.cc
 * @brief Preserves native I/O diagnostics across supported targets.
 */

#include "uv-error.h"
#include "../../error.h"

#include <uv.h>

namespace XOS::Comet::Detail {
namespace {

/**
 * @brief Formats libuv statuses in their own domain.
 */
class UvCategory final : public std::error_category {
public:

    /**
     * @brief Name the error domain.
     * @return Static category name.
     */
    const char* name() const noexcept override {
        return "libuv";
    }

    /**
     * @brief Format a native error.
     * @param value Libuv status.
     * @return Error message.
     */
    std::string message(int value) const override {
        return uv_strerror(value);
    }
};

}  // namespace

/**
 * @brief Map a libuv status.
 * @param status Native completion.
 * @return Corresponding error.
 */
std::error_code UvError(int status) noexcept {
    static const UvCategory kCategory;
    switch (status) {
    case 0:               return {};
    case UV_EOF:          return MakeError(Error::PEER_CLOSED);
    case UV_ECANCELED:    return std::make_error_code(std::errc::operation_canceled);
    case UV_ENOSYS:
    case UV_ENOTSUP:      return std::make_error_code(std::errc::operation_not_supported);
    case UV_EINVAL:       return std::make_error_code(std::errc::invalid_argument);
    case UV_ENOBUFS:      return std::make_error_code(std::errc::no_buffer_space);
    case UV_ENOMEM:       return std::make_error_code(std::errc::not_enough_memory);
    case UV_ENOTCONN:     return std::make_error_code(std::errc::not_connected);
    case UV_ECONNREFUSED: return std::make_error_code(std::errc::connection_refused);
    case UV_EADDRINUSE:   return std::make_error_code(std::errc::address_in_use);
    case UV_ECONNRESET:   return std::make_error_code(std::errc::connection_reset);
    default:              return {status, kCategory};
    }
}

}  // namespace XOS::Comet::Detail
