/**
 * @file mail-transport.h
 * @brief Shared libcurl transport for mail protocols.
 */

#ifndef NXR_NET_PROTOCOL_MAIL_MAIL_TRANSPORT_H
#define NXR_NET_PROTOCOL_MAIL_MAIL_TRANSPORT_H

#include "../../core/stop-token.h"
#include "mail-options.h"
#include "../../core/curl-support.h"
#include "../../core/io-task.h"

#include <string_view>

namespace Net::Detail {

/**
 * @brief Reject line breaks, null bytes and other control bytes in command fields.
 * @param field Value destined for a libcurl mail command or credential option.
 * @throws std::invalid_argument If the field contains a control byte.
 */
void ValidateField(std::string_view field);

/**
 * @brief Join a server origin with a mail protocol path.
 * @param origin Validated origin for this operation.
 * @param path Protocol-specific path without its first slash.
 * @return Complete absolute URL.
 * @throws std::invalid_argument If the service endpoint is not configured.
 */
std::string MailUrl(std::string_view origin, std::string_view path = {});

/**
 * @brief Configure one independent mail transfer with TLS and timeout settings.
 * @param options Shared immutable account settings.
 * @param protocols Allowed plaintext and TLS schemes for the chosen protocol.
 * @param stop Stop token borrowed for the transfer's lifetime.
 * @param error Buffer to receive the libcurl diagnostic.
 * @return Configured easy handle.
 */
EasyHandle ConfigureMail(
    const MailOptions&     options,
    const char*            protocols,
    const Net::StopToken& stop,
    char*                  error);

/**
 * @brief Interpret the libcurl result after an SMTP, IMAP or POP3 transfer.
 * @param result Easy-interface transfer status.
 * @param error libcurl diagnostic buffer.
 * @param stop Stop token associated with the transfer.
 * @throws Error If the transfer failed or was cancelled.
 */
void CheckMailTransfer(CURLcode result, const char* error, const Net::StopToken& stop);

/**
 * @brief Read a mail response on the shared reactor.
 * @param options Shared account settings that also own the origin.
 * @param origin Borrowed server origin owned by options.
 * @param protocols Curl protocol allowlist for this service.
 * @param path Owned request path without the first slash.
 * @param stop Optional cancellation token.
 * @return Task that returns raw mail response bytes.
 */
IoTask<std::string> ReceiveMail(
    std::shared_ptr<const MailOptions> options,
    std::string_view                   origin,
    const char*                        protocols,
    std::string                        path,
    Net::StopToken                    stop);

}  // namespace Net::Detail

#endif  // NXR_NET_PROTOCOL_MAIL_MAIL_TRANSPORT_H
