/**
 * @file entropy.cc
 * @brief Entropy capability boundary for host-provided transports.
 */

#include "../entropy.h"

#if defined(__wasi__)
#include <wasi/api.h>
#elif defined(__APPLE__)
#include <CommonCrypto/CommonRandom.h>
#elif defined(__EMSCRIPTEN__)
#include <unistd.h>
#endif

namespace XOS::Memberlist::Detail {

/**
 * @brief Fills a nonce using host randomness when the platform exposes it.
 * @param bytes Complete output buffer.
 * @return True when initialized by the system, false if a provider is required.
 */
bool FillEntropy(std::span<std::uint8_t> bytes) {
#if defined(__wasi__)
    return __wasi_random_get(bytes.data(), bytes.size()) == 0;
#elif defined(__APPLE__)
    return CCRandomGenerateBytes(bytes.data(), bytes.size()) == kCCSuccess;
#elif defined(__EMSCRIPTEN__)
    return getentropy(bytes.data(), bytes.size()) == 0;
#else
    static_cast<void>(bytes);
    return false;
#endif
}

}
