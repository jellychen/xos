/**
 * @file system-support.h
 * @brief Declares the networking support query.
 */

#ifndef XOS_NET_SYSTEM_SUPPORT_H
#define XOS_NET_SYSTEM_SUPPORT_H

#include "common/types/system-support.h"

namespace Net {

/**
 * @brief Network features that can be queried even when their client was omitted.
 */
enum class Protocol {
    /**
     * @brief HTTP requests and downloads.
     */
    HTTP,

    /**
     * @brief HTTP over TLS.
     */
    HTTPS,

    /**
     * @brief WebSocket connections using ws.
     */
    WEBSOCKET,

    /**
     * @brief WebSocket connections using wss.
     */
    WSS,

    /**
     * @brief DNS over HTTPS.
     */
    DNS,

    /**
     * @brief IP and HTTP endpoint reachability.
     */
    PING,

    /**
     * @brief DHCPv4 leases.
     */
    DHCP,

    /**
     * @brief Network time queries.
     */
    NTP,

    /**
     * @brief SNMP queries.
     */
    SNMP,

    /**
     * @brief SSDP discovery.
     */
    SSDP,

    /**
     * @brief MQTT messaging.
     */
    MQTT,

    /**
     * @brief MQTT over TLS.
     */
    MQTTS,

    /**
     * @brief FTP file transfers.
     */
    FTP,

    /**
     * @brief FTP over TLS.
     */
    FTPS,

    /**
     * @brief SSH file transfers.
     */
    SFTP,

    /**
     * @brief SMTP submission.
     */
    SMTP,

    /**
     * @brief SMTP over TLS.
     */
    SMTPS,

    /**
     * @brief IMAP mail access.
     */
    IMAP,

    /**
     * @brief IMAP over TLS.
     */
    IMAPS,

    /**
     * @brief POP3 mail access.
     */
    POP3,

    /**
     * @brief POP3 over TLS.
     */
    POP3S,

    /**
     * @brief SSH command execution.
     */
    SSH,

    /**
     * @brief SMB file access.
     */
    SMB,

    /**
     * @brief ARP packet decoding.
     */
    ARP,

    /**
     * @brief ICMP packet decoding.
     */
    ICMP,

    /**
     * @brief Live network capture.
     */
    CAPTURE,

    /**
     * @brief Offline capture file reading.
     */
    CAPTURE_FILE,
};

/**
 * @brief Check a protocol without connecting, opening devices or requesting permissions.
 * @param protocol Feature to check, including the exact scheme when TLS is required.
 * @return Support in the current build and linked backend, or UNSUPPORTED for unknown values.
 */
[[nodiscard]] XOS::SystemSupport GetProtocolSupport(Protocol protocol) noexcept;

/**
 * @brief Query the networking capabilities of the current system and build.
 * @details The query does not open devices or request permissions.
 * @return The component's system support level.
 */
[[nodiscard]] XOS::SystemSupport IsCurrentSystemSupported() noexcept;

}  // namespace Net

#endif  // XOS_NET_SYSTEM_SUPPORT_H
