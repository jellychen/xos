/**
 * @file entropy.h
 * @brief Platform cryptographic randomness used for wire nonces.
 */

#ifndef XOS_MEMBERLIST_BACKEND_ENTROPY_H
#define XOS_MEMBERLIST_BACKEND_ENTROPY_H

#include <cstdint>
#include <span>

namespace XOS::Memberlist::Detail {

/**
 * @brief Fills a buffer with system-generated cryptographic randomness.
 * @param bytes Buffer to initialize in full.
 * @return True on success, false when no secure source is available.
 */
bool FillEntropy(std::span<std::uint8_t> bytes);

}

#endif
