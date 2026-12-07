/**
 * @file tls-session.cc
 * @brief Exchanges Schannel handshake and record tokens over the existing IOCP transport.
 */

#include "tls-session.h"

#include "../../../../common/functional/scope-exit.h"

#include <algorithm>
#include <utility>

namespace XOS::Service::Detail {
namespace {

constexpr ULONG kContextFlags = ASC_REQ_SEQUENCE_DETECT | ASC_REQ_REPLAY_DETECT |
                                ASC_REQ_CONFIDENTIALITY | ASC_REQ_ALLOCATE_MEMORY |
                                ASC_REQ_EXTENDED_ERROR | ASC_REQ_STREAM;

}  // namespace

/**
 * @brief Prepare the initially invalid Schannel session handle.
 * @param credentials Borrowed inbound server credentials.
 */
SchannelSession::SchannelSession(CredHandle& credentials) : credentials_(credentials) {
    SecInvalidateHandle(&context_);
}

/**
 * @brief Release an established or partially formed TLS context.
 */
SchannelSession::~SchannelSession() {
    if (SecIsValidHandle(&context_)) {
        DeleteSecurityContext(&context_);
    }
}

/**
 * @brief Check initial handshake completion.
 * @return True for a connected record stream.
 */
bool SchannelSession::IsReady() const noexcept {
    return ready_;
}

/**
 * @brief Process a Schannel token and adopt the output for the event loop.
 * @param input Borrowed handshake input tokens, or null at local shutdown.
 * @param output Destination for generated TLS records.
 * @return Native Schannel result.
 */
SECURITY_STATUS SchannelSession::Token(SecBufferDesc* input, std::string& output) {
    SecBuffer     token{0, SECBUFFER_TOKEN, nullptr};
    SecBufferDesc buffers{SECBUFFER_VERSION, 1, &token};
    ULONG         attributes = 0;
    TimeStamp     expires{};
    auto          status = AcceptSecurityContext(
        &credentials_,
        SecIsValidHandle(&context_) ? &context_ : nullptr,
        input,
        kContextFlags,
        SECURITY_NATIVE_DREP,
        &context_,
        &buffers,
        &attributes,
        &expires);
    Common::ScopeExit release([&]() noexcept {
        if (token.pvBuffer != nullptr) {
            FreeContextBuffer(token.pvBuffer);
        }
    });
    if (status == SEC_I_COMPLETE_NEEDED || status == SEC_I_COMPLETE_AND_CONTINUE) {
        const bool more = status == SEC_I_COMPLETE_AND_CONTINUE;
        status          = CompleteAuthToken(&context_, &buffers);
        if (status == SEC_E_OK && more) {
            status = SEC_I_CONTINUE_NEEDED;
        }
    }
    if (token.pvBuffer != nullptr && token.cbBuffer != 0) {
        output.append(static_cast<const char*>(token.pvBuffer), token.cbBuffer);
    }
    return status;
}

/**
 * @brief Process partial or complete handshake records, then decode application data.
 * @param wire Borrowed ciphertext from IOCP.
 * @param plain Destination for decrypted data.
 * @param closed Output peer TLS close status.
 * @return True on success or when more input is required.
 */
bool SchannelSession::Receive(std::string_view wire, std::string& plain, bool& closed) {
    if (wire.size() > 256 * 1024 - input_.size()) {
        return false;
    }
    input_.append(wire);
    while (!input_.empty()) {
        if (!ready_) {
            SecBuffer parts[]{
                {static_cast<ULONG>(input_.size()), SECBUFFER_TOKEN, input_.data()},
                {                                0, SECBUFFER_EMPTY,       nullptr},
            };
            SecBufferDesc in{SECBUFFER_VERSION, 2, parts};
            const auto    status = Token(&in, output_);
            if (status == SEC_E_INCOMPLETE_MESSAGE) {
                return true;
            }
            if (status != SEC_E_OK && status != SEC_I_CONTINUE_NEEDED) {
                return false;
            }
            const auto extra = parts[1].BufferType == SECBUFFER_EXTRA ? parts[1].cbBuffer : 0;
            if (extra >= input_.size()) {
                return false;
            }
            input_.erase(0, input_.size() - extra);
            if (status == SEC_E_OK) {
                ready_ = QueryContextAttributesW(&context_, SECPKG_ATTR_STREAM_SIZES, &sizes_) ==
                         SEC_E_OK;
                if (!ready_ || sizes_.cbMaximumMessage == 0) {
                    return false;
                }
            }
            continue;
        }

        SecBuffer parts[]{
            {static_cast<ULONG>(input_.size()),  SECBUFFER_DATA, input_.data()},
            {                                0, SECBUFFER_EMPTY,       nullptr},
            {                                0, SECBUFFER_EMPTY,       nullptr},
            {                                0, SECBUFFER_EMPTY,       nullptr},
        };
        SecBufferDesc in{SECBUFFER_VERSION, 4, parts};
        const auto    status = DecryptMessage(&context_, &in, 0, nullptr);
        if (status == SEC_E_INCOMPLETE_MESSAGE) {
            return true;
        }
        if (status == SEC_I_CONTEXT_EXPIRED) {
            closed = true;
            return true;
        }
        if (status != SEC_E_OK) {
            return false;
        }
        ULONG extra = 0;
        for (const auto& part : parts) {
            if (part.BufferType == SECBUFFER_DATA && part.cbBuffer != 0) {
                plain.append(static_cast<const char*>(part.pvBuffer), part.cbBuffer);
            } else if (part.BufferType == SECBUFFER_EXTRA) {
                extra = part.cbBuffer;
            }
        }
        if (extra >= input_.size()) {
            return false;
        }
        input_.erase(0, input_.size() - extra);
    }
    return true;
}

/**
 * @brief Package a bounded sequence of TLS records with optional close_notify.
 * @param plain Borrowed queued application bytes, consumed after encryption.
 * @param wire Destination for complete records.
 * @param closing Whether all plaintext should be followed by a TLS alert.
 * @return True on success.
 */
bool SchannelSession::Prepare(std::string& plain, std::string& wire, bool closing) {
    wire = std::exchange(output_, {});
    if (!ready_) {
        return true;
    }
    std::size_t offset = 0;
    while (offset < plain.size() && offset < 64 * 1024) {
        const auto  size = std::min<std::size_t>(plain.size() - offset, sizes_.cbMaximumMessage);
        std::string record(sizes_.cbHeader + size + sizes_.cbTrailer, '\0');
        std::copy_n(plain.data() + offset, size, record.data() + sizes_.cbHeader);
        SecBuffer parts[]{
            {         sizes_.cbHeader,  SECBUFFER_STREAM_HEADER,                          record.data()},
            {static_cast<ULONG>(size),           SECBUFFER_DATA,        record.data() + sizes_.cbHeader},
            {        sizes_.cbTrailer, SECBUFFER_STREAM_TRAILER, record.data() + sizes_.cbHeader + size},
            {                       0,          SECBUFFER_EMPTY,                                nullptr},
        };
        SecBufferDesc out{SECBUFFER_VERSION, 4, parts};
        if (EncryptMessage(&context_, 0, &out, 0) != SEC_E_OK) {
            return false;
        }
        for (const auto& part : parts) {
            if (part.cbBuffer != 0) {
                wire.append(static_cast<const char*>(part.pvBuffer), part.cbBuffer);
            }
        }
        offset += size;
    }
    plain.erase(0, offset);
    if (closing && plain.empty() && !shutdown_) {
        DWORD         command = SCHANNEL_SHUTDOWN;
        SecBuffer     token{sizeof(command), SECBUFFER_TOKEN, &command};
        SecBufferDesc in{SECBUFFER_VERSION, 1, &token};
        if (ApplyControlToken(&context_, &in) != SEC_E_OK) {
            return false;
        }
        const auto status = Token(nullptr, wire);
        if (status != SEC_E_OK && status != SEC_I_CONTEXT_EXPIRED) {
            return false;
        }
        shutdown_ = true;
    }
    return true;
}

}  // namespace XOS::Service::Detail
