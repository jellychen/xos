/**
 * @file connection.h
 * @brief Stores per-client protocol state and bounded socket queues.
 */

#ifndef XOS_SERVICE_CONNECTION_H
#define XOS_SERVICE_CONNECTION_H

#include "http-parser.h"
#include "websocket.h"
#include "tls-session.h"

#include <memory>

#include <chrono>

namespace XOS::Service::Detail {

/**
 * @brief Tracks one stream accepted by the event loop.
 */
struct Connection {
    std::uintptr_t                        listener_;  ///< Owning TCP listener identity.
    std::chrono::steady_clock::time_point active_;    ///< Last transport progress or acceptance.
    HttpParser                            http_;  ///< Request framing until HTTP exits or upgrades.
    WebSocketState                        websocket_;    ///< Fragment state after an upgrade.
    std::unique_ptr<TlsSession>           tls_;          ///< Optional per-stream TLS engine.
    std::string                           input_;        ///< Unconsumed stream input.
    std::string                           output_;       ///< Bytes waiting behind the active write.
    std::size_t                           sending_ = 0;  ///< Bytes belonging to the active write.
    bool                                  reading_ = false;  ///< A stream read is armed.
    bool upgraded_ = false;  ///< The connection has entered WebSocket mode.
    bool closing_  = false;  ///< Close after the queued output is sent.
};

}  // namespace XOS::Service::Detail

#endif  // XOS_SERVICE_CONNECTION_H
