/**
 * @file prime.cc
 * @brief Primality tests and prime generation through OpenSSL BIGNUM.
 */

#include "prime.h"

// The compatibility API permits selecting an explicit number of Miller-Rabin rounds.
#define OPENSSL_SUPPRESS_DEPRECATED
#include "openssl-support.h"

#include <algorithm>
#include <stdexcept>

#include <openssl/err.h>

namespace XOS::Crypto {

namespace {

/**
 * @brief Asks OpenSSL to test a candidate and distinguishes provider failures.
 * @param candidate Candidate of at least two.
 * @param context Working arithmetic context.
 * @return Whether the candidate is probably prime.
 */
bool IsPrime(const BIGNUM* candidate, BN_CTX* context) {
    const int result = BN_check_prime(candidate, context, nullptr);
    if (result < 0 || (result == 0 && ERR_peek_error() != 0)) {
        Detail::Fail("check prime candidate");
    }
    return result == 1;
}

/**
 * @brief Samples an arithmetic progression within the exact requested bit range.
 * @param result Output prime.
 * @param bits Requested bit size.
 * @param safe Whether to also test (p - 1) / 2 for primality.
 * @param modulus Positive modulus.
 * @param residue Residue below the modulus.
 * @param context Working arithmetic context.
 */
void GenerateConstrained(
    BIGNUM*       result,
    int           bits,
    bool          safe,
    const BIGNUM* modulus,
    const BIGNUM* residue,
    BN_CTX*       context) {
    const Detail::BigNum first(BN_new());
    const Detail::BigNum last(BN_new());
    const Detail::BigNum count(BN_new());
    const Detail::BigNum index(BN_new());
    const Detail::BigNum scratch(BN_new());
    if (!first || !last || !count || !index || !scratch) {
        Detail::Fail("allocate constrained prime state");
    }
    Detail::Check(BN_set_bit(first.get(), bits - 1), "set prime lower bound");
    Detail::Check(BN_set_bit(last.get(), bits), "set prime upper bound");
    Detail::Check(BN_sub_word(last.get(), 1), "set inclusive prime upper bound");

    // Move the first candidate up to the requested residue without truncating the modulus.
    Detail::Check(BN_sub(scratch.get(), residue, first.get()), "subtract prime lower bound");
    Detail::Check(BN_nnmod(scratch.get(), scratch.get(), modulus, context), "align prime residue");
    Detail::Check(BN_add(first.get(), first.get(), scratch.get()), "find first constrained value");
    if (BN_cmp(first.get(), last.get()) > 0) {
        throw std::invalid_argument("prime constraints have no candidates at the requested size");
    }
    Detail::Check(
        BN_sub(scratch.get(), last.get(), first.get()), "size constrained prime interval");
    Detail::Check(
        BN_div(count.get(), nullptr, scratch.get(), modulus, context),
        "count constrained prime candidates");
    Detail::Check(BN_add_word(count.get(), 1), "count inclusive prime interval");
    Detail::Check(BN_gcd(scratch.get(), modulus, residue, context), "check prime residue");
    if (!BN_is_one(scratch.get())) {
        // The common factor is the only possible prime in this progression.
        if (BN_num_bits(scratch.get()) == bits && BN_cmp(scratch.get(), first.get()) == 0 &&
            IsPrime(scratch.get(), context)) {
            if (!BN_copy(result, scratch.get())) {
                Detail::Fail("copy constrained prime");
            }
            if (!safe) {
                return;
            }
            Detail::Check(BN_rshift1(scratch.get(), result), "derive safe-prime factor");
            if (IsPrime(scratch.get(), context)) {
                return;
            }
        }
        throw std::invalid_argument("prime constraints require a nontrivial factor");
    }

    const bool finite = BN_num_bits(count.get()) <= 12;
    // Exhaust small intervals. Larger intervals get a bound to avoid hanging on hostile inputs.
    const auto attempts = finite ? static_cast<std::size_t>(BN_get_word(count.get()))
                                 : 256 * static_cast<std::size_t>(std::min(bits, 4096));
    Detail::Check(
        BN_priv_rand_range_ex(index.get(), count.get(), 0, context),
        "sample constrained prime index");
    for (std::size_t attempt = 0; attempt < attempts; ++attempt) {
        Detail::Check(BN_mul(result, index.get(), modulus, context), "scale prime candidate");
        Detail::Check(BN_add(result, result, first.get()), "select prime candidate");
        if (!safe || (bits <= 3 || BN_mod_word(result, 4) == 3)) {
            if (IsPrime(result, context)) {
                if (!safe) {
                    return;
                }
                Detail::Check(BN_rshift1(scratch.get(), result), "derive safe-prime factor");
                if (IsPrime(scratch.get(), context)) {
                    return;
                }
            }
        }
        if (finite) {
            Detail::Check(BN_add_word(index.get(), 1), "advance prime index");
            if (BN_cmp(index.get(), count.get()) == 0) {
                BN_zero(index.get());
            }
        } else {
            Detail::Check(
                BN_priv_rand_range_ex(index.get(), count.get(), 0, context),
                "sample constrained prime index");
        }
    }
    throw std::runtime_error("no constrained prime found");
}

}  // namespace

/**
 * @brief Checks primality and distinguishes a composite number from provider failure.
 * @param candidate Unsigned big-endian number.
 * @param checks Explicit trial count, or zero for the default.
 * @return True for a probable prime.
 */
bool CheckPrimeSync(ByteView candidate, int checks) {
    if (checks < 0) {
        throw std::invalid_argument("primality checks cannot be negative");
    }
    Detail::Begin();
    const auto number = Detail::ReadNumber(candidate);
    // This compatibility entry point is the only BIGNUM API accepting a trial count.
    const int result = checks == 0 ? BN_check_prime(number.get(), nullptr, nullptr)
                                   : BN_is_prime_ex(number.get(), checks, nullptr, nullptr);
    if (result < 0 || (result == 0 && ERR_peek_error() != 0)) {
        Detail::Fail("check primality");
    }
    return result == 1;
}

/**
 * @brief Validates modular constraints before passing them to prime generation.
 * @param bits Requested prime size.
 * @param safe Whether to require a safe prime.
 * @param add Optional modulus.
 * @param remainder Optional residue.
 * @return Big-endian prime.
 */
Bytes GeneratePrimeSync(int bits, bool safe, ByteView add, ByteView remainder) {
    if (bits < (safe ? 3 : 2) || (add.empty() && !remainder.empty())) {
        throw std::invalid_argument("invalid prime generation parameters");
    }
    Detail::Begin();
    const auto           modulus = add.empty() ? Detail::BigNum{} : Detail::ReadNumber(add);
    const Detail::BigNum result(BN_new());
    const Detail::Handle<BN_CTX, BN_CTX_free> context(BN_CTX_new());
    if (!result || !context) {
        Detail::Fail("allocate prime generation context");
    }
    if (!modulus) {
        Detail::Check(
            BN_generate_prime_ex2(
                result.get(), bits, safe, nullptr, nullptr, nullptr, context.get()),
            "generate prime");
        return Detail::WriteNumber(result.get());
    }
    auto residue = remainder.empty() ? Detail::BigNum(BN_new()) : Detail::ReadNumber(remainder);
    if (!residue) {
        Detail::Fail("allocate prime residue");
    }
    if (remainder.empty()) {
        Detail::Check(BN_set_word(residue.get(), safe ? 3 : 1), "set default prime residue");
    }
    if (BN_is_zero(modulus.get()) || BN_cmp(residue.get(), modulus.get()) >= 0) {
        throw std::invalid_argument("invalid prime modulus or residue");
    }
    if (safe && bits > 3 && !BN_is_bit_set(modulus.get(), 0) && !BN_is_bit_set(modulus.get(), 1) &&
        BN_mod_word(residue.get(), 4) != 3) {
        throw std::invalid_argument("safe-prime residue must permit values congruent to 3 mod 4");
    }
    GenerateConstrained(result.get(), bits, safe, modulus.get(), residue.get(), context.get());
    return Detail::WriteNumber(result.get());
}

}  // namespace XOS::Crypto
