/**
 * @file openssl-session.cc
 * @brief Translates TLS records to application bytes without accessing a socket.
 */

#include "openssl-session.h"

#include <algorithm>
#include <array>

#include <openssl/err.h>

namespace XOS::Service::Detail {

/**
 * @brief Take ownership of the server session.
 * @param ssl Owned TLS state.
 */
OpenSslSession::OpenSslSession(std::unique_ptr<SSL, decltype(&SSL_free)>&& ssl)
    : ssl_(std::move(ssl)) {
}

/**
 * @brief Feed ciphertext and run the handshake or the application record decoder.
 * @param wire Newly received transport bytes.
 * @param plain Output cleartext.
 * @param closed Set when the peer sends close_notify.
 * @return True on successful progress or when additional input is required.
 */
bool OpenSslSession::Receive(std::string_view wire, std::string& plain, bool& closed) {
    std::size_t accepted = 0;
    if (!BIO_write_ex(SSL_get_rbio(ssl_.get()), wire.data(), wire.size(), &accepted) ||
        accepted != wire.size()) {
        return false;
    }
    ERR_clear_error();
    if (!SSL_is_init_finished(ssl_.get())) {
        const int result = SSL_do_handshake(ssl_.get());
        if (result != 1) {
            return SSL_get_error(ssl_.get(), result) == SSL_ERROR_WANT_READ;
        }
    }
    std::array<char, 16384> buffer;
    while (true) {
        std::size_t size   = 0;
        const int   result = SSL_read_ex(ssl_.get(), buffer.data(), buffer.size(), &size);
        if (result == 1) {
            plain.append(buffer.data(), size);
        } else {
            const int error = SSL_get_error(ssl_.get(), result);
            closed          = error == SSL_ERROR_ZERO_RETURN;
            return closed || error == SSL_ERROR_WANT_READ;
        }
    }
}

/**
 * @brief Encrypt a bounded plaintext batch, then collect pending TLS records in wire order.
 * @param plain Application data retained until successfully encrypted.
 * @param wire Output for the native transport.
 * @param closing Emit close_notify after the final application record.
 * @return True if TLS is healthy.
 */
bool OpenSslSession::Prepare(std::string& plain, std::string& wire, bool closing) {
    auto* bio = SSL_get_wbio(ssl_.get());
    if (SSL_is_init_finished(ssl_.get())) {
        ERR_clear_error();
        if (!plain.empty()) {
            const auto  batch  = std::min<std::size_t>(plain.size(), 64 * 1024);
            std::size_t sent   = 0;
            const int   result = SSL_write_ex(ssl_.get(), plain.data(), batch, &sent);
            if (result == 1) {
                plain.erase(0, sent);
            } else if (SSL_get_error(ssl_.get(), result) != SSL_ERROR_WANT_READ) {
                return false;
            }
        }
        if (closing && plain.empty() && !shutdown_sent_) {
            const int result = SSL_shutdown(ssl_.get());
            if (result < 0 && SSL_get_error(ssl_.get(), result) != SSL_ERROR_WANT_READ) {
                return false;
            }
            shutdown_sent_ = (SSL_get_shutdown(ssl_.get()) & SSL_SENT_SHUTDOWN) != 0;
        }
    }
    const auto size = BIO_ctrl_pending(bio);
    if (size != 0) {
        wire.resize(size);
        std::size_t produced = 0;
        if (!BIO_read_ex(bio, wire.data(), size, &produced) || produced != size) {
            return false;
        }
    }
    return true;
}

}  // namespace XOS::Service::Detail
