/**
 * @file scrypt-options.h
 * @brief Resource parameters for scrypt.
 */

#ifndef XOS_CRYPTO_SCRYPT_OPTIONS_H
#define XOS_CRYPTO_SCRYPT_OPTIONS_H

#include <cstdint>

namespace XOS::Crypto {

/**
 * @brief Scrypt cost parameters with Node.js defaults.
 */
struct ScryptOptions {
    std::uint64_t cost_            = 16384;      // CPU and memory cost N.
    std::uint64_t block_size_      = 8;          // Block size r.
    std::uint64_t parallelization_ = 1;          // Parallelization factor p.
    std::uint64_t max_memory_      = 32u << 20;  // Maximum temporary memory in bytes.
};

}  // namespace XOS::Crypto

#endif
