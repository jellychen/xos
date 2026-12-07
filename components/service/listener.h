/**
 * @file listener.h
 * @brief Stores registered protocol handlers and listener socket identities.
 */

#ifndef XOS_SERVICE_LISTENER_H
#define XOS_SERVICE_LISTENER_H

#include "service.h"
#include "tls-context.h"

namespace XOS::Service::Detail {

/**
 * @brief Describes one listener and its optional DNS datagram socket.
 */
struct Listener {
    EventLoop::HttpHandler      http_;       ///< HTTP handler, empty for standalone WS or DNS.
    EventLoop::WebSocketHandler websocket_;  ///< Optional WebSocket handler.
    EventLoop::WebSocketFilter  filter_;     ///< Optional WebSocket handshake filter.
    EventLoop::DnsHandler       dns_;        ///< DNS handler, identifies a DNS listener.
    std::unique_ptr<TlsContext> tls_;        ///< Optional server TLS configuration.
    std::uintptr_t              udp_ = 0;    ///< Companion datagram socket for DNS.
};

}  // namespace XOS::Service::Detail

#endif  // XOS_SERVICE_LISTENER_H
