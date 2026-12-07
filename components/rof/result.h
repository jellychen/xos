/**
 * @file result.h
 * @brief Result type for ROF operations.
 */

#ifndef NXR_ROF_RESULT_H
#define NXR_ROF_RESULT_H

#include "common/types/result.h"

#include <system_error>

namespace XOS::Rof {

/**
 * @brief A value or an error code. Corrupt archives report std::errc::illegal_byte_sequence.
 * @tparam T Successful payload type.
 */
template <class T>
using Result = XOS::Common::Result<T, std::error_code>;

}  // namespace XOS::Rof

#endif  // NXR_ROF_RESULT_H
