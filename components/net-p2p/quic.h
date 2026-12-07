/**
 * @file quic.h
 * @brief Declares private OpenSSL ownership and error helpers.
 */

#ifndef XOS_NET_P2P_QUIC_H
#define XOS_NET_P2P_QUIC_H

#include "progress.h"

#include <cstdint>
#include <memory>
#include <string_view>

#include <openssl/ssl.h>

namespace XOS::NetP2p::Detail {

/**
 * @brief Owns an OpenSSL object and releases it with its matching routine.
 * @tparam T Object type.
 * @tparam Free OpenSSL release routine.
 */
template <typename T, void (*Free)(T*)>
struct OpenSslDeleter {
    /**
     * @brief Releases the supplied object.
     * @param object Object allocated by OpenSSL.
     */
    void operator()(T* object) const noexcept {
        Free(object);
    }
};

using QuicHandle = std::unique_ptr<SSL, OpenSslDeleter<SSL, SSL_free>>;
using TlsContext = std::unique_ptr<SSL_CTX, OpenSslDeleter<SSL_CTX, SSL_CTX_free>>;
using KeyHandle  = std::unique_ptr<EVP_PKEY, OpenSslDeleter<EVP_PKEY, EVP_PKEY_free>>;
using BioAddress = std::unique_ptr<BIO_ADDR, OpenSslDeleter<BIO_ADDR, BIO_ADDR_free>>;

/**
 * @brief Throws with the available OpenSSL diagnostic.
 * @param operation Name of the failed operation.
 * @throws std::runtime_error Always.
 */
[[noreturn]] void ThrowQuicError(std::string_view operation);

/**
 * @brief Checks a failed nonblocking I/O operation.
 * @param handle QUIC object that performed I/O.
 * @param result Result of the immediately preceding OpenSSL call.
 * @param operation Name to include if the failure is terminal.
 * @param allowEof Whether orderly stream EOF is a valid outcome here.
 * @return Pending or orderly EOF.
 * @throws std::runtime_error If the failure is terminal.
 */
[[nodiscard]] Progress
CheckQuicIo(SSL* handle, int result, std::string_view operation, bool allowEof = false);

/**
 * @brief Checks that an error code can be encoded as a QUIC varint.
 * @param code Application error code.
 * @throws std::invalid_argument If the code is out of range.
 */
void CheckErrorCode(std::uint64_t code);

}  // namespace XOS::NetP2p::Detail

#endif
