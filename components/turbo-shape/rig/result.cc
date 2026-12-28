/**
 * @file result.cc
 * @brief Provides the success test for rig operations.
 */

#include "result.h"

namespace XOS::TS::Rig {

/**
 * @brief Checks for complete success, including final validation.
 * @return True only when no operation failed.
 */
Result::operator bool() const noexcept {
    return status_ == Status::OK;
}

}
