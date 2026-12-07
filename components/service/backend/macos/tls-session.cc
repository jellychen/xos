/**
 * @file tls-session.cc
 * @brief Adapts Apple Secure Transport to the service transport without creating a socket.
 */

#include "tls-session.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <utility>

namespace XOS::Service::Detail {

/**
 * @brief Create and configure a server TLS context.
 * @param identity Server TLS identity and optional intermediates.
 */
AppleTlsSession::AppleTlsSession(CFArrayRef identity) {
    context_ = SSLCreateContext(kCFAllocatorDefault, kSSLServerSide, kSSLStreamType);
    if (context_ != nullptr && (SSLSetProtocolVersionMin(context_, kTLSProtocol12) != noErr ||
                                SSLSetProtocolVersionMax(context_, kTLSProtocol12) != noErr ||
                                SSLSetCertificate(context_, identity) != noErr ||
                                SSLSetIOFuncs(context_, Read, Write) != noErr ||
                                SSLSetConnection(context_, this) != noErr)) {
        CFRelease(std::exchange(context_, nullptr));
    }
}

/**
 * @brief Release the TLS context without writing to a closed transport.
 */
AppleTlsSession::~AppleTlsSession() {
    if (context_ != nullptr) {
        CFRelease(context_);
    }
}

/**
 * @brief Check whether Secure Transport created and accepted its configuration.
 * @return True for a valid context.
 */
bool AppleTlsSession::IsValid() const noexcept {
    return context_ != nullptr;
}

/**
 * @brief Read the session's completed-handshake flag.
 * @return True after successful handshaking.
 */
bool AppleTlsSession::IsReady() const noexcept {
    return ready_;
}

/**
 * @brief Consume a bounded native read and decode available application data.
 * @param wire New ciphertext from the service backend.
 * @param plain Appended decrypted application bytes.
 * @param closed Output TLS close state.
 * @return True when another receive or send can be scheduled.
 */
bool AppleTlsSession::Receive(std::string_view wire, std::string& plain, bool& closed) {
    input_.erase(0, std::exchange(offset_, 0));
    input_.append(wire);
    if (!ready_) {
        const auto status = SSLHandshake(context_);
        ready_            = status == noErr;
        if (!ready_) {
            return status == errSSLWouldBlock;
        }
    }
    std::array<char, 16384> buffer;
    while (true) {
        std::size_t size   = 0;
        const auto  status = SSLRead(context_, buffer.data(), buffer.size(), &size);
        plain.append(buffer.data(), size);
        if (status != noErr) {
            closed = status == errSSLClosedGraceful;
            return closed || status == errSSLWouldBlock;
        }
        if (size == 0) {
            return true;
        }
    }
}

/**
 * @brief Serialize up to 64 KiB and send the TLS close record when requested.
 * @param plain Pending application bytes.
 * @param wire Destination for generated ciphertext.
 * @param closing Whether the final application response has been produced.
 * @return True when the operation can continue or has succeeded.
 */
bool AppleTlsSession::Prepare(std::string& plain, std::string& wire, bool closing) {
    if (ready_) {
        if (!plain.empty()) {
            std::size_t size = 0;
            const auto  status =
                SSLWrite(context_, plain.data(), std::min<std::size_t>(plain.size(), 65536), &size);
            if (status != noErr) {
                return false;
            }
            plain.erase(0, size);
        }
        if (closing && plain.empty() && !closed_) {
            if (SSLClose(context_) != noErr) {
                return false;
            }
            closed_ = true;
        }
    }
    wire = std::exchange(output_, {});
    return true;
}

/**
 * @brief Supply as much pending ciphertext as available on this thread.
 * @param connection Opaque TLS session.
 * @param data Destination buffer.
 * @param size Requested byte count, replaced with the transferred byte count.
 * @return noErr for a full read or errSSLWouldBlock for a short read.
 */
OSStatus
AppleTlsSession::Read(SSLConnectionRef connection, void* data, std::size_t* size) noexcept {
    auto&      self      = *static_cast<AppleTlsSession*>(const_cast<void*>(connection));
    const auto requested = *size;
    *size                = std::min(requested, self.input_.size() - self.offset_);
    if (*size != 0) {
        std::memcpy(data, self.input_.data() + self.offset_, *size);
        self.offset_ += *size;
    }
    return *size == requested ? OSStatus{noErr} : OSStatus{errSSLWouldBlock};
}

/**
 * @brief Collect a TLS record on the same event loop thread.
 * @param connection Opaque TLS session.
 * @param data Record bytes.
 * @param size Number of record bytes.
 * @return noErr when all bytes were queued.
 */
OSStatus
AppleTlsSession::Write(SSLConnectionRef connection, const void* data, std::size_t* size) noexcept {
    auto& self = *static_cast<AppleTlsSession*>(const_cast<void*>(connection));
    try {
        self.output_.append(static_cast<const char*>(data), *size);
        return noErr;
    } catch (...) {
        *size = 0;
        return errSSLInternal;
    }
}

}  // namespace XOS::Service::Detail
