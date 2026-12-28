/**
 * @file runtime-error.cc
 * @brief Formats the error variants used by the runtime.
 * @details C++20 adaptation of SolidCraft runtime and SolidCore sessions. See solid/NOTICE.
 */

#include "runtime-error.h"

namespace XOS::TS::Solid {

/**
 * @brief Returns the application-facing error text for matching a native failure.
 * @return Owned display string.
 */
std::string RuntimeError::Text() const {
    switch (kind_) {
    case RuntimeErrorKind::INVALID:   return "invalid input: " + message_;
    case RuntimeErrorKind::TOO_LARGE: return "the operation failed: not supported yet: " + message_;
    case RuntimeErrorKind::INTERNAL:  return "kernel internal error: " + message_;
    case RuntimeErrorKind::FAILED:    return "the operation failed: " + message_;
    }
    return message_;
}

}
