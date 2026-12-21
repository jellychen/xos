/**
 * @file cache-line.h
 * @brief Shared CPU placement policy for independently written scheduling data.
 */

#ifndef MINIOS_KERNEL_CACHE_LINE_H
#define MINIOS_KERNEL_CACHE_LINE_H

namespace XOS::MiniOS::Detail {

/*
 * The current A53 layout targets 64-byte cache lines. This is a placement
 * policy, not a runtime measurement. Only separate independent writers or
 * control traffic from local counters. Keep read-mostly arrays dense.
 */
constexpr unsigned kCacheLineBytes = 64;

}  // namespace XOS::MiniOS::Detail

#endif
