/**
 * @file connection.h
 * @brief Stores per-client protocol state and bounded socket queues.
 */

#ifndef XOS_SERVICE_CONNECTION_H
#define XOS_SERVICE_CONNECTION_H

#include "../protocol/http/http-parser.h"
#include "../protocol/websocket/websocket.h"
#include "../protocol/smtp/smtp.h"
#include "../protocol/mailbox/mailbox.h"
#include "../protocol/mqtt/mqtt.h"
#include "../protocol/ssh/session.h"
#include "tls-session.h"

#include <memory>

#include <chrono>

namespace XOS::Service::Detail {

/**
 * @brief Tracks one stream accepted by the event loop.
 */
struct Connection {
    /**
     * @brief Owning TCP listener identity.
     */
    std::uintptr_t listener_;
    /**
     * @brief Last transport progress or acceptance.
     */
    std::chrono::steady_clock::time_point active_;
    /**
     * @brief Request framing until HTTP exits or upgrades.
     */
    HttpParser http_;
    /**
     * @brief Fragment state after an upgrade.
     */
    WebSocketState websocket_;
#if XOS_SERVICE_SMTP
    /**
     * @brief SMTP transaction state for mail connections.
     */
    SmtpState smtp_;

#endif

#if XOS_SERVICE_IMAP || XOS_SERVICE_POP3
    /**
     * @brief Authenticated mailbox session.
     */
    MailboxState mailbox_;
#endif

#if XOS_SERVICE_MQTT
    /**
     * @brief Session subscriptions and MQTT packet state.
     */
    MqttState mqtt_;
#endif

    /**
     * @brief Optional encrypted SSH session.
     */
    std::unique_ptr<SshSession> ssh_;

    /**
     * @brief A mail protocol has issued its initial greeting.
     */
    bool mail_ready_ = false;

    /**
     * @brief Optional per-stream TLS engine.
     */
    std::unique_ptr<TlsSession> tls_;
    /**
     * @brief Unconsumed stream input.
     */
    std::string input_;
    /**
     * @brief Bytes waiting behind the active write.
     */
    std::string output_;
    /**
     * @brief Bytes belonging to the active write.
     */
    std::size_t sending_ = 0;
    /**
     * @brief A deferred application send is scheduled.
     */
    bool deferred_write_ = false;
    /**
     * @brief A stream read is armed.
     */
    bool reading_ = false;
    /**
     * @brief The connection has entered WebSocket mode.
     */
    bool upgraded_ = false;
    /**
     * @brief Close after the queued output is sent.
     */
    bool closing_ = false;
};

}  // namespace XOS::Service::Detail

#endif  // XOS_SERVICE_CONNECTION_H
