/**
 * @file quic.cc
 * @brief Converts OpenSSL failures into the library's public error contract.
 */

#include "backend-config.h"

#if defined(XOS_NET_P2P_HAS_QUIC)

#include "quic.h"

#include <array>
#include <stdexcept>
#include <string>

#include <openssl/err.h>

namespace XOS::NetP2p::Detail {

/**
 * @brief Throws an error and drains the current thread's OpenSSL error queue.
 * @param operation Name of the failed operation.
 * @throws std::runtime_error Always.
 */
void ThrowQuicError(std::string_view operation) {
    // Include the entire stack because lower layers often hold the useful detail.
    std::string           message(operation);
    std::array<char, 256> reason{};
    for (auto error = ERR_get_error(); error != 0; error = ERR_get_error()) {
        ERR_error_string_n(error, reason.data(), reason.size());
        message.append(": ").append(reason.data());
    }
    throw std::runtime_error(message);
}

/**
 * @brief Distinguishes transport backpressure and orderly EOF from failures.
 * @param handle QUIC object that performed I/O.
 * @param result Result of the immediately preceding OpenSSL call.
 * @param operation Name to include if the failure is terminal.
 * @param allowEof Whether orderly stream EOF is valid.
 * @return Pending or orderly EOF.
 * @throws std::runtime_error If the failure is terminal.
 */
Progress CheckQuicIo(SSL* handle, int result, std::string_view operation, bool allowEof) {
    // SSL_get_error consumes context from the call just made on this thread.
    const int error = SSL_get_error(handle, result);
    if (error == SSL_ERROR_WANT_READ || error == SSL_ERROR_WANT_WRITE) {
        return Progress::PENDING;
    }
    // On a QUIC stream read, ZERO_RETURN reports a FIN. The state query can
    // already report a connection close if FIN and CONNECTION_CLOSE arrived together.
    if (allowEof && error == SSL_ERROR_ZERO_RETURN) {
        return Progress::END_OF_STREAM;
    }
    ThrowQuicError(operation);
}

/**
 * @brief Checks that an error code fits the QUIC 62-bit wire format.
 * @param code Application error code to validate.
 * @throws std::invalid_argument If the code cannot be represented.
 */
void CheckErrorCode(std::uint64_t code) {
    if (code >= (std::uint64_t{1} << 62)) {
        throw std::invalid_argument("QUIC application error code exceeds 62 bits");
    }
}

}  // namespace XOS::NetP2p::Detail

#endif
