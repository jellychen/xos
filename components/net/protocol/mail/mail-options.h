/**
 * @file mail-options.h
 * @brief Mail endpoints, credentials and transfer limits.
 */

#ifndef NXR_NET_PROTOCOL_MAIL_MAIL_OPTIONS_H
#define NXR_NET_PROTOCOL_MAIL_MAIL_OPTIONS_H

#include <chrono>
#include <cstddef>
#include <filesystem>
#include <string>

namespace Net {

/**
 * @brief Configures SMTP, IMAP and POP3 services for one account.
 */
struct MailOptions {
    /**
     * @brief Server origins, with an optional port and no credentials or mailbox path.
     */
    std::string smtp_url_, imap_url_, pop3_url_;

    /**
     * @brief Optional credentials used by the configured services.
     */
    std::string username_, password_;

    /**
     * @brief Optional PEM CA bundle. Otherwise the TLS backend uses its default trust.
     */
    std::filesystem::path ca_file_;

    /**
     * @brief DNS, connection and TLS timeout in milliseconds.
     */
    std::chrono::milliseconds connect_timeout_{10000};

    /**
     * @brief Whole transfer timeout in milliseconds.
     */
    std::chrono::milliseconds timeout_{30000};

    /**
     * @brief Upper bound for uploaded messages and downloaded responses.
     */
    std::size_t max_message_bytes_ = 16 * 1024 * 1024;

    /**
     * @brief Require TLS. Plain scheme URLs request a mandatory STARTTLS or STLS upgrade.
     */
    bool require_tls_ = true;
};

}  // namespace Net

#endif  // NXR_NET_PROTOCOL_MAIL_MAIL_OPTIONS_H
