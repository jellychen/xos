/**
 * @file stream-state.h
 * @brief Retains the owning connection and stream handle.
 */

#ifndef XOS_NET_P2P_STREAM_STATE_H
#define XOS_NET_P2P_STREAM_STATE_H

#include "quic.h"

#include <utility>

namespace XOS::NetP2p::Detail {

class Session;

/**
 * @brief Holds a stream together with the session it requires.
 */
class StreamState {
public:

    /**
     * @brief Takes ownership of a QUIC stream handle.
     * @param session Session that opened or accepted the stream.
     * @param handle Owned stream handle.
     */
    StreamState(const std::shared_ptr<Session>& session, QuicHandle&& handle) noexcept
        : session_(session), handle_(std::move(handle)) {
    }

    /**
     * @brief Keeps the parent QUIC connection alive until the stream is freed.
     */
    std::shared_ptr<Session> session_;

    /**
     * @brief Owns the stream's OpenSSL object.
     */
    QuicHandle handle_;
};

}  // namespace XOS::NetP2p::Detail

#endif
