/**
 * @file client.cc
 * @brief Submits SMTP envelopes and RFC 5322 messages.
 */

#include "protocol/mail/client.h"
#include "core/completion.h"
#include "protocol/mail/transport.h"
#include "core/io-payload.h"
#include "core/io-wait.h"

#include <algorithm>
#include <cstring>
#include <limits>

namespace Net {
namespace {

using Detail::SetOption;

/**
 * @brief Owns the SMTP envelope address list.
 */
using Recipients = std::unique_ptr<curl_slist, decltype(&curl_slist_free_all)>;

/**
 * @brief Check SMTP envelope arguments and payload size before copying or submitting them.
 * @param options Configured transfer limits.
 * @param sender SMTP envelope sender.
 * @param recipients SMTP envelope recipients.
 * @param message Complete RFC 5322 bytes.
 * @throws std::invalid_argument If the envelope or message is empty or violates size or field
 * rules.
 */
void ValidateMessage(
    const MailOptions&                options,
    std::string_view                  sender,
    std::span<const std::string_view> recipients,
    std::string_view                  message) {
    Detail::ValidateField(sender);
    if (sender.empty() || recipients.empty() || message.empty() ||
        message.size() > options.max_message_bytes_ ||
        message.size() > static_cast<std::uintmax_t>(std::numeric_limits<curl_off_t>::max())) {
        throw std::invalid_argument(
            "SMTP requires a sender, recipients and a message within its byte limit");
    }
    for (const auto recipient : recipients) {
        Detail::ValidateField(recipient);
        if (recipient.empty()) {
            throw std::invalid_argument("SMTP recipient must not be empty");
        }
    }
}

/**
 * @brief Copy pending SMTP message bytes into libcurl's upload buffer.
 * @param data Destination buffer.
 * @param size Size of one buffer element.
 * @param count Number of available elements.
 * @param context Borrowed view advanced past the copied bytes.
 * @return Byte count copied, or zero on end of input.
 */
std::size_t ReadMessage(char* data, std::size_t size, std::size_t count, void* context) noexcept {
    auto&      pending = *static_cast<std::string_view*>(context);
    const auto bytes   = std::min(pending.size(), size * count);
    if (bytes != 0) {
        std::memcpy(data, pending.data(), bytes);
        pending.remove_prefix(bytes);
    }
    return bytes;
}

/**
 * @brief Build an owning libcurl envelope recipient list before submitting mail.
 * @param recipients Borrowed SMTP addresses.
 * @return Recipient list retained throughout the transfer.
 */
Recipients RecipientList(std::span<const std::string_view> recipients) {
    Recipients addresses(nullptr, curl_slist_free_all);
    for (const auto recipient : recipients) {
        const std::string address(recipient);
        auto*             updated = curl_slist_append(addresses.get(), address.c_str());
        if (!updated) {
            throw std::bad_alloc();
        }
        if (!addresses) {
            addresses.reset(updated);
        }
    }
    return addresses;
}

/**
 * @brief Run one SMTP submission on the network reactor.
 * @param options Shared mail transport configuration.
 * @param sender Envelope sender.
 * @param recipients Owned envelope recipient list.
 * @param data Borrowed or owned message bytes.
 * @param stop Optional cancellation token.
 * @return Suspended SMTP operation.
 */
Detail::IoTask<void> SubmitMail(
    std::shared_ptr<const MailOptions> options,
    std::string                        sender,
    Recipients                         recipients,
    Detail::IoPayload                  data,
    Net::StopToken                    stop) {
    const auto url = Detail::MailUrl(options->smtp_url_);
    char       error[CURL_ERROR_SIZE]{};
    auto       message = data.View();
    auto       handle  = Detail::ConfigureMail(*options, "smtp,smtps", stop, error);
    auto*      easy    = handle.get();
    SetOption(easy, CURLOPT_URL, url.c_str());
    SetOption(easy, CURLOPT_MAIL_FROM, sender.c_str());
    SetOption(easy, CURLOPT_MAIL_RCPT, recipients.get());
    SetOption(easy, CURLOPT_UPLOAD, 1L);
    SetOption(easy, CURLOPT_READFUNCTION, &ReadMessage);
    SetOption(easy, CURLOPT_READDATA, &message);
    SetOption(easy, CURLOPT_INFILESIZE_LARGE, static_cast<curl_off_t>(message.size()));
    Detail::CheckMailTransfer((co_await Detail::AwaitCurl(easy)).first, error, stop);
    co_return std::monostate{};
}

}  // namespace

/**
 * @brief Submit a complete RFC 5322 message over SMTP.
 * @param sender SMTP envelope sender.
 * @param recipients SMTP envelope addresses.
 * @param message Message bytes borrowed until return.
 * @param stop Optional cancellation token.
 */
void MailClient::Send(
    std::string_view                  sender,
    std::span<const std::string_view> recipients,
    std::string_view                  message,
    Net::StopToken                   stop) const {
    ValidateMessage(*options_, sender, recipients, message);
    SubmitMail(
        options_, std::string(sender), RecipientList(recipients), Detail::IoPayload(message), stop)
        .Start(Detail::Deadline(options_->timeout_), stop)
        .get();
}

/**
 * @brief Submit an SMTP message on the shared I/O reactor.
 * @param sender SMTP envelope sender copied before returning.
 * @param recipients SMTP envelope addresses copied before returning.
 * @param message Raw RFC 5322 message copied before returning.
 * @param stop Optional cancellation token.
 * @return Future for SMTP completion.
 */
std::future<void> MailClient::SendAsync(
    std::string_view                  sender,
    std::span<const std::string_view> recipients,
    std::string_view                  message,
    Net::StopToken                   stop) const {
    return Detail::SubmitFuture<void>([&](auto completion) {
        StartSend(sender, recipients, message, stop, std::move(completion));
    });
}

/**
 * @brief Submit the operation and dispatch its result on the shared Net callback thread.
 * @param sender SMTP envelope sender copied before returning.
 * @param recipients SMTP envelope addresses copied before returning.
 * @param message Complete RFC 5322 message copied before returning.
 * @param onComplete Owned callback for the completed outcome.
 * @param stop Optional cancellation token.
 * @return Future for callback dispatch.
 */
std::future<void> MailClient::SendWithCallback(
    std::string_view sender,
    std::span<const std::string_view> recipients,
    std::string_view message,
    AsyncCallback<void> onComplete,
    Net::StopToken stop) const {
    return Detail::SubmitCallback<void>(std::move(onComplete), [&](auto completion) {
        StartSend(sender, recipients, message, stop, std::move(completion));
    });
}

/**
 * @brief Submit with the selected completion.
 * @param sender SMTP envelope sender copied before returning.
 * @param recipients SMTP envelope addresses copied before returning.
 * @param message Complete RFC 5322 message copied before returning.
 * @param stop Optional cancellation token.
 * @param completion Owned result endpoint.
 */
void MailClient::StartSend(
    std::string_view sender,
    std::span<const std::string_view> recipients,
    std::string_view message,
    Net::StopToken stop,
    Detail::Completion<void> completion) const {
    ValidateMessage(*options_, sender, recipients, message);
    SubmitMail(
               options_,
               std::string(sender),
               RecipientList(recipients),
               Detail::IoPayload::Copy(message),
               stop)
        .Start(std::move(completion), Detail::Deadline(options_->timeout_), stop);
}

}  // namespace Net
