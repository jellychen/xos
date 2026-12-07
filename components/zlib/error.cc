/**
 * @file error.cc
 * @brief Implements structured native codec errors.
 */

#include "error.h"

namespace XOS::Zlib {

/**
 * @brief Store a native status code and diagnostic.
 * @param status Numeric status.
 * @param code Symbolic status name.
 * @param message Human-readable diagnostic.
 */
Error::Error(int status, std::string_view code, const char* message)
    : std::runtime_error(message), status_(status), code_(code) {
}

/**
 * @brief Read the numeric status.
 * @return Native status, or zero for an error raised by the stream.
 */
int Error::Status() const noexcept {
    return status_;
}

/**
 * @brief Read the symbolic status name.
 * @return Name that remains valid while this exception is alive.
 */
std::string_view Error::Code() const noexcept {
    return code_;
}

}  // namespace XOS::Zlib
