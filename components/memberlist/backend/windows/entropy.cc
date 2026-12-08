/**
 * @file entropy.cc
 * @brief Windows system entropy for memberlist authentication nonces.
 */

#include "../entropy.h"

#include <windows.h>
#include <bcrypt.h>

namespace XOS::Memberlist::Detail {

/**
 * @brief Fills a nonce from the Windows system RNG.
 * @param bytes Required output bytes.
 * @return True on successful initialization.
 */
bool FillEntropy(std::span<std::uint8_t> bytes) {
    return BCryptGenRandom(
               nullptr,
               bytes.data(),
               static_cast<ULONG>(bytes.size()),
               BCRYPT_USE_SYSTEM_PREFERRED_RNG) == 0;
}

}
