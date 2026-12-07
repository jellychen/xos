/**
 * @file limit.h
 * @brief Defines shared parser and writer nesting limits.
 */

#ifndef COMMON_JSON_LIMIT_H
#define COMMON_JSON_LIMIT_H

#include <cstddef>

namespace XOS::Common::Detail {

/**
 * @brief Maximum recursive array and object depth for JSON.
 */
inline constexpr std::size_t kJsonMaxDepth = 128;

}  // namespace XOS::Common::Detail

#endif  // COMMON_JSON_LIMIT_H
