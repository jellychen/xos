/**
 * @file result.h
 * @brief Defines network proxy results with native error information.
 */

#ifndef XOS_NET_PROXY_RESULT_H
#define XOS_NET_PROXY_RESULT_H

#include "common/types/result.h"

#include <system_error>

namespace XOS::NetProxy {

/**
 * @brief Owns a value or an error with its original error category.
 */
template <class T>
using Result = Common::Result<T, std::error_code>;

}  // namespace XOS::NetProxy

#endif  // XOS_NET_PROXY_RESULT_H
