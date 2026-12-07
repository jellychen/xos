/**
 * @file listener.h
 * @brief Stores registered protocol handlers and listener socket identities.
 */

#ifndef XOS_SERVICE_LISTENER_H
#define XOS_SERVICE_LISTENER_H

#include "../service.h"
#include "tls-context.h"
#include "../protocol/ssh/context.h"

#include <optional>

namespace XOS::Service::Detail {

/**
 * @brief Describes one listener and its optional DNS datagram socket.
 */
struct Listener {
    /**
     * @brief HTTP handler, empty for standalone WS or DNS.
     */
    EventLoop::HttpHandler http_;
    /**
     * @brief Optional WebSocket handler.
     */
    EventLoop::WebSocketHandler websocket_;
    /**
     * @brief Optional WebSocket handshake filter.
     */
    EventLoop::WebSocketFilter filter_;
    /**
     * @brief DNS handler, identifies a DNS listener.
     */
    EventLoop::DnsHandler dns_;
    /**
     * @brief Optional server TLS configuration.
     */
    std::unique_ptr<TlsContext> tls_;
    /**
     * @brief Companion datagram socket for DNS.
     */
    std::uintptr_t udp_ = 0;

    /**
     * @brief Delivery callback for SMTP connections.
     */
    EventLoop::MailHandler mail_;

    /**
     * @brief Optional SMTP envelope recipient policy.
     */
    EventLoop::RecipientFilter recipients_;

    /**
     * @brief Local UTC reference at the time the NTP listener was opened.
     */
    std::optional<std::chrono::system_clock::time_point> ntp_;

    /**
     * @brief Optional SSH server identity and callbacks.
     */
    std::unique_ptr<SshContext> ssh_;

    /**
     * @brief Authentication and INBOX snapshot callback.
     */
    EventLoop::MailboxHandler mailbox_;
    /**
     * @brief IMAP when set, POP3 when cleared.
     */
    bool imap_ = false;
    /**
     * @brief Whether this listener is an MQTT broker.
     */
    bool mqtt_ = false;
    /**
     * @brief Optional MQTT CONNECT authentication.
     */
    EventLoop::MqttAuthenticator mqtt_auth_;
};

}  // namespace XOS::Service::Detail

#endif  // XOS_SERVICE_LISTENER_H
