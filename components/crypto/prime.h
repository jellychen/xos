/**
 * @file prime.h
 * @brief Prime generation and primality testing.
 */

#ifndef XOS_CRYPTO_PRIME_H
#define XOS_CRYPTO_PRIME_H

#include "crypto-features.h"

#if XOS_CRYPTO_HAS_PRIME
#include "bytes.h"

namespace XOS::Crypto {

/**
 * @brief Tests whether an unsigned big-endian candidate is probably prime.
 * @param candidate Candidate magnitude.
 * @param checks Number of Miller-Rabin tests, or zero for the provider default.
 * @return True for a probable prime.
 */
[[nodiscard]] bool CheckPrimeSync(ByteView candidate, int checks = 0);

/**
 * @brief Generates a prime with optional modular constraints.
 * @param bits Exact prime size, in bits.
 * @param safe Require (prime - 1) / 2 to also be prime.
 * @param add Optional positive modulus.
 * @param remainder Optional residue smaller than the modulus.
 * @return Unsigned big-endian prime.
 */
[[nodiscard]] Bytes
GeneratePrimeSync(int bits, bool safe = false, ByteView add = {}, ByteView remainder = {});

}  // namespace XOS::Crypto
#endif

#endif
