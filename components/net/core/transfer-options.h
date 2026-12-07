/**
 * @file transfer-options.h
 * @brief Credentials, trust settings and limits for file or message transfers.
 */

#ifndef NXR_NET_CORE_TRANSFER_OPTIONS_H
#define NXR_NET_CORE_TRANSFER_OPTIONS_H

#include <chrono>
#include <cstddef>
#include <filesystem>
#include <string>

namespace Net {

/**
 * @brief Controls one family of libcurl transfers.
 */
struct TransferOptions {
    /**
     * @brief Optional protocol credentials passed separately from transfer URLs.
     */
    std::string username_, password_;

    /**
     * @brief PEM bundle for verifying servers using TLS.
     */
    std::filesystem::path ca_file_;

    /**
     * @brief OpenSSH known-hosts file required for SFTP.
     */
    std::filesystem::path known_hosts_;

    /**
     * @brief Optional private key and its passphrase for SFTP authentication.
     */
    std::filesystem::path private_key_;
    std::string           key_passphrase_;

    /**
     * @brief Connect timeout and total operation window, in milliseconds.
     */
    std::chrono::milliseconds connect_timeout_{10000}, timeout_{30000};

    /**
     * @brief Maximum bytes buffered for one file, list or MQTT message.
     */
    std::size_t max_bytes_ = 16 * 1024 * 1024;

    /**
     * @brief Require protected FTP and MQTT transports by default.
     */
    bool require_tls_ = true;
};

}  // namespace Net

#endif  // NXR_NET_CORE_TRANSFER_OPTIONS_H
