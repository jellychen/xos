/**
 * @file openssl-support.h
 * @brief Private OpenSSL ownership and error handling.
 */

#ifndef XOS_CRYPTO_OPENSSL_SUPPORT_H
#define XOS_CRYPTO_OPENSSL_SUPPORT_H

#include "bytes.h"

#include <memory>
#include <string>
#include <string_view>

#include <openssl/bio.h>
#include <openssl/bn.h>
#include <openssl/evp.h>

namespace XOS::Crypto::Detail {

/**
 * @brief Stateless RAII deleter for a native object.
 * @tparam Release OpenSSL release function.
 */
template <auto Release>
struct Deleter {
    /**
     * @brief Releases a non-null native object.
     * @param value Owned object.
     */
    template <class T>
    void operator()(T* value) const noexcept {
        Release(value);
    }
};

template <class T, auto Release>
using Handle = std::unique_ptr<T, Deleter<Release>>;

using Bio             = Handle<BIO, BIO_free>;
using BigNum          = Handle<BIGNUM, BN_clear_free>;
using Key             = Handle<EVP_PKEY, EVP_PKEY_free>;
using KeyContext      = Handle<EVP_PKEY_CTX, EVP_PKEY_CTX_free>;
using DigestAlgorithm = Handle<EVP_MD, EVP_MD_free>;
using DigestContext   = Handle<EVP_MD_CTX, EVP_MD_CTX_free>;

/**
 * @brief Clears stale thread-local errors before a top-level operation.
 */
void Begin() noexcept;

/**
 * @brief Reports a failed OpenSSL operation and drains its error queue.
 * @param operation Operation being performed.
 * @throws std::runtime_error Always, with the available OpenSSL diagnostics.
 */
[[noreturn]] void Fail(std::string_view operation);

/**
 * @brief Checks an OpenSSL result that reports success as one.
 * @param result OpenSSL return value.
 * @param operation Operation being performed.
 */
void Check(int result, std::string_view operation);

/**
 * @brief Narrows a byte count for a legacy OpenSSL API.
 * @param size Byte count to convert.
 * @return Byte count within the range of int.
 * @throws std::length_error If the narrowing would lose bits.
 */
[[nodiscard]] int IntSize(std::size_t size);

/**
 * @brief Copies a name into a NUL-terminated OpenSSL string.
 * @param value Name without embedded NULs.
 * @return Owned name.
 * @throws std::invalid_argument For invalid names.
 */
[[nodiscard]] std::string Name(std::string_view value);

/**
 * @brief Checks whether the digest accepts a message without an algorithm-specific key.
 * @param digest Fetched OpenSSL digest.
 * @return True for standalone message digests.
 */
[[nodiscard]] bool IsMessageDigest(const EVP_MD* digest) noexcept;

/**
 * @brief Checks whether the cipher is exposed through the message cipher API.
 * @param cipher Fetched OpenSSL cipher.
 * @return True for ciphers that do not require TLS record controls.
 */
[[nodiscard]] bool IsMessageCipher(const EVP_CIPHER* cipher) noexcept;

/**
 * @brief Fetches an available digest, resolving legacy OpenSSL aliases when needed.
 * @param algorithm NUL-terminated digest name.
 * @return Owned provider digest.
 */
[[nodiscard]] DigestAlgorithm FetchDigest(const char* algorithm);

/**
 * @brief Gives OpenSSL a non-null pointer even for empty binary input.
 * @param bytes Borrowed binary data, possibly empty.
 * @return Pointer usable with the supplied byte count.
 */
[[nodiscard]] const unsigned char* Data(ByteView bytes) noexcept;

/**
 * @brief Borrows binary input through a read-only BIO.
 * @param bytes Storage that must outlive the returned BIO.
 * @return Owned BIO.
 */
[[nodiscard]] Bio ReadBio(ByteView bytes);

/**
 * @brief Copies the available data from an in-memory BIO.
 * @param bio Memory BIO to read.
 * @return Owned binary data.
 */
[[nodiscard]] Bytes ReadMemory(BIO* bio);

/**
 * @brief Decodes an unsigned integer from big-endian bytes.
 * @param bytes Big-endian integer.
 * @return Owned integer cleared on destruction.
 */
[[nodiscard]] BigNum ReadNumber(ByteView bytes);

/**
 * @brief Encodes an integer with optional leading zero bytes.
 * @param number Non-negative native integer.
 * @param size Minimum output length, in bytes.
 * @return Owned unsigned big-endian representation.
 */
[[nodiscard]] Bytes WriteNumber(const BIGNUM* number, std::size_t size = 0);

}  // namespace XOS::Crypto::Detail

#endif
