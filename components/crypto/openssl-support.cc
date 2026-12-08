/**
 * @file openssl-support.cc
 * @brief Shared native crypto adapter helpers.
 */

#include "openssl-support.h"

#include <algorithm>
#include <limits>
#include <stdexcept>

#include <openssl/err.h>
#include <openssl/obj_mac.h>

/* The public headers never expose a libcrypto type or macro. */
#if OPENSSL_VERSION_NUMBER < 0x30600000L
#error "XOS::Crypto requires OpenSSL 3.6 or newer"
#endif

namespace XOS::Crypto::Detail {

/**
 * @brief Starts a fresh diagnostic scope on the calling thread.
 */
void Begin() noexcept {
    ERR_clear_error();
}

/**
 * @brief Captures all available errors before throwing.
 * @param operation Name to include in the exception.
 */
void Fail(std::string_view operation) {
    std::string message(operation);
    while (const auto code = ERR_get_error()) {
        char description[256];
        ERR_error_string_n(code, description, sizeof(description));
        message.append(": ").append(description);
    }
    throw std::runtime_error(message);
}

/**
 * @brief Rejects unsuccessful OpenSSL calls.
 * @param result Native return value.
 * @param operation Operation being performed.
 */
void Check(int result, std::string_view operation) {
    if (result != 1) {
        Fail(operation);
    }
}

/**
 * @brief Prevents truncation at int-sized OpenSSL interfaces.
 * @param size Byte count to convert.
 * @return Checked byte count.
 */
int IntSize(std::size_t size) {
    if (size > static_cast<std::size_t>(std::numeric_limits<int>::max())) {
        throw std::length_error("crypto input exceeds the OpenSSL size limit");
    }
    return static_cast<int>(size);
}

/**
 * @brief Creates a checked NUL-terminated algorithm or parameter name.
 * @param value Name to pass to OpenSSL.
 * @return Owned copy.
 */
std::string Name(std::string_view value) {
    if (value.empty() || value.find('\0') != std::string_view::npos) {
        throw std::invalid_argument("invalid crypto name");
    }
    return std::string(value);
}

/**
 * @brief Excludes the ML-DSA helper that must be initialized with a signing key.
 * @param digest Fetched OpenSSL digest.
 * @return True if the implementation accepts ordinary digest calls.
 */
bool IsMessageDigest(const EVP_MD* digest) noexcept {
    return EVP_MD_is_a(digest, "ML-DSA-MU") != 1;
}

/**
 * @brief Excludes ciphers that require an external TLS record and MAC-key setup.
 * @param cipher Fetched OpenSSL cipher.
 * @return True for general-purpose message ciphers.
 */
bool IsMessageCipher(const EVP_CIPHER* cipher) noexcept {
    constexpr auto kRecordFlags = EVP_CIPH_FLAG_ENC_THEN_MAC | EVP_CIPH_FLAG_TLS1_1_MULTIBLOCK;
    // The legacy RC4/HMAC construction handles TLS records without advertising either flag.
    return (EVP_CIPHER_get_flags(cipher) & kRecordFlags) == 0 &&
           EVP_CIPHER_get_nid(cipher) != NID_rc4_hmac_md5;
}

/**
 * @brief Maps aliases such as RSA-SHA256 to a fetchable provider name.
 * @param algorithm Digest name to resolve.
 * @return Provider digest.
 */
DigestAlgorithm FetchDigest(const char* algorithm) {
    DigestAlgorithm digest(EVP_MD_fetch(nullptr, algorithm, nullptr));
    if (!digest) {
        const auto* legacy = EVP_get_digestbyname(algorithm);
        if (legacy) {
            Begin();
            digest.reset(EVP_MD_fetch(nullptr, EVP_MD_get0_name(legacy), nullptr));
        }
    }
    if (!digest) {
        Fail("fetch digest");
    }
    if (!IsMessageDigest(digest.get())) {
        throw std::invalid_argument("digest requires an algorithm-specific key");
    }
    return digest;
}

/**
 * @brief Supplies a sentinel for empty data where OpenSSL interprets null specially.
 * @param bytes Data to pass to OpenSSL.
 * @return Pointer to data or the sentinel.
 */
const unsigned char* Data(ByteView bytes) noexcept {
    static constexpr unsigned char kEmpty = 0;
    return bytes.empty() ? &kEmpty : bytes.data();
}

/**
 * @brief Wraps the input without copying it.
 * @param bytes Borrowed input.
 * @return Owned read-only BIO.
 */
Bio ReadBio(ByteView bytes) {
    Bio bio(BIO_new_mem_buf(Data(bytes), IntSize(bytes.size())));
    if (!bio) {
        Fail("create memory BIO");
    }
    return bio;
}

/**
 * @brief Copies a memory BIO before the underlying BIO is freed.
 * @param bio Memory BIO.
 * @return Owned copy of its contents.
 */
Bytes ReadMemory(BIO* bio) {
    const char* data = nullptr;
    const auto  size = BIO_get_mem_data(bio, &data);
    if (size <= 0) {
        return {};
    }
    const auto* begin = reinterpret_cast<const std::uint8_t*>(data);
    return {begin, begin + size};
}

/**
 * @brief Decodes an unsigned big-endian integer.
 * @param bytes Integer magnitude.
 * @return Owned integer.
 */
BigNum ReadNumber(ByteView bytes) {
    BigNum number(BN_bin2bn(Data(bytes), IntSize(bytes.size()), nullptr));
    if (!number) {
        Fail("decode integer");
    }
    return number;
}

/**
 * @brief Exports the integer without sign or native byte order.
 * @param number Integer to encode.
 * @param size Minimum output length.
 * @return Owned big-endian bytes.
 */
Bytes WriteNumber(const BIGNUM* number, std::size_t size) {
    if (!number || BN_is_negative(number)) {
        throw std::invalid_argument("expected an unsigned integer");
    }
    Bytes output(std::max(size, static_cast<std::size_t>(BN_num_bytes(number))));
    if (!output.empty() && BN_bn2binpad(number, output.data(), IntSize(output.size())) < 0) {
        Fail("encode integer");
    }
    return output;
}

}  // namespace XOS::Crypto::Detail
