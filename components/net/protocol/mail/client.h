/**
 * @file client.h
 * @brief Bounded SMTP submission and IMAP and POP3 retrieval.
 */

#ifndef NXR_NET_PROTOCOL_MAIL_CLIENT_H
#define NXR_NET_PROTOCOL_MAIL_CLIENT_H

#include "core/async-callback.h"
#include "core/stop-token.h"
#include "options.h"

#include <cstdint>
#include <future>
#include <memory>
#include <span>
#include <string_view>

namespace Net {

/**
 * @brief Provides independent synchronous and asynchronous mail transfers for one account.
 */
class MailClient final {
public:

    /**
     * @brief Validate and retain an account configuration.
     * @param options Mail services, authentication and transfer limits.
     * @throws std::invalid_argument If a configured origin or limit is invalid.
     */
    explicit MailClient(MailOptions options);

#if !defined(NXR_NET_HAS_SMTP) || NXR_NET_HAS_SMTP
    /**
     * @brief Submit an RFC 5322 message through SMTP.
     * @param sender SMTP envelope sender.
     * @param recipients SMTP envelope addresses, separate from the message headers.
     * @param message Complete message with CRLF line endings. The bytes are borrowed until return.
     * @param stop Optional cancellation token.
     * @throws Error If the transfer fails, times out or is cancelled.
     */
    void Send(
        std::string_view                  sender,
        std::span<const std::string_view> recipients,
        std::string_view                  message,
        Net::StopToken                   stop = {}) const;

    /**
     * @brief Submit a message asynchronously.
     * @param sender SMTP envelope sender copied before returning.
     * @param recipients SMTP envelope addresses copied before returning.
     * @param message Complete RFC 5322 message copied before returning.
     * @param stop Optional cancellation token.
     * @return Future for SMTP completion.
     * @throws Error If the shared reactor cannot admit the operation.
     */
    [[nodiscard]] std::future<void> SendAsync(
        std::string_view                  sender,
        std::span<const std::string_view> recipients,
        std::string_view                  message,
        Net::StopToken                   stop = {}) const;

    /**
     * @brief Start the operation and report its outcome on the shared Net callback thread.
     * @param sender SMTP envelope sender copied before returning.
     * @param recipients SMTP envelope addresses copied before returning.
     * @param message Complete RFC 5322 message copied before returning.
     * @param onComplete Owned callback for the completed outcome.
     * @param stop Optional cancellation token.
     * @return Future settled after the callback returns, carrying any operation or callback failure.
     */
    std::future<void> SendWithCallback(
        std::string_view sender,
        std::span<const std::string_view> recipients,
        std::string_view message,
        AsyncCallback<void> onComplete,
        Net::StopToken stop = {}) const;

#endif

#if !defined(NXR_NET_HAS_IMAP) || NXR_NET_HAS_IMAP
    /**
     * @brief List top-level IMAP mailboxes.
     * @param stop Optional cancellation token.
     * @return Raw IMAP LIST response lines.
     */
    [[nodiscard]] std::string ListImap(Net::StopToken stop = {}) const;

    /**
     * @brief List top-level IMAP mailboxes asynchronously.
     * @param stop Optional cancellation token.
     * @return Future for the raw IMAP LIST response lines.
     */
    [[nodiscard]] std::future<std::string> ListImapAsync(Net::StopToken stop = {}) const;

    /**
     * @brief Start the operation and report its outcome on the shared Net callback thread.
     * @param onComplete Owned callback for the completed outcome.
     * @param stop Optional cancellation token.
     * @return Future settled after the callback returns, carrying any operation or callback failure.
     */
    std::future<void> ListImapWithCallback(
        AsyncCallback<std::string> onComplete,
        Net::StopToken stop = {}) const;

    /**
     * @brief Retrieve an IMAP message by UID. The server may mark the message as seen.
     * @param uid Nonzero message UID within the chosen mailbox.
     * @param mailbox Server mailbox name, borrowed until return.
     * @param stop Optional cancellation token.
     * @return Raw message bytes.
     */
    [[nodiscard]] std::string FetchImap(
        std::uint32_t    uid,
        std::string_view mailbox = "INBOX",
        Net::StopToken  stop    = {}) const;

    /**
     * @brief Retrieve an IMAP message by UID asynchronously.
     * @param uid Nonzero message UID within the chosen mailbox.
     * @param mailbox Server mailbox name, copied before returning.
     * @param stop Optional cancellation token.
     * @return Future for the raw message bytes.
     */
    [[nodiscard]] std::future<std::string> FetchImapAsync(
        std::uint32_t    uid,
        std::string_view mailbox = "INBOX",
        Net::StopToken  stop    = {}) const;

    /**
     * @brief Start the operation and report its outcome on the shared Net callback thread.
     * @param uid Nonzero message UID within the chosen mailbox.
     * @param onComplete Owned callback for the completed outcome.
     * @param mailbox Server mailbox name, copied before returning.
     * @param stop Optional cancellation token.
     * @return Future settled after the callback returns, carrying any operation or callback failure.
     */
    std::future<void> FetchImapWithCallback(
        std::uint32_t uid,
        AsyncCallback<std::string> onComplete,
        std::string_view mailbox = "INBOX",
        Net::StopToken stop = {}) const;

#endif

#if !defined(NXR_NET_HAS_POP3) || NXR_NET_HAS_POP3
    /**
     * @brief List POP3 message numbers and sizes.
     * @param stop Optional cancellation token.
     * @return Raw POP3 LIST response lines.
     */
    [[nodiscard]] std::string ListPop3(Net::StopToken stop = {}) const;

    /**
     * @brief List POP3 messages asynchronously.
     * @param stop Optional cancellation token.
     * @return Future for the raw POP3 LIST response lines.
     */
    [[nodiscard]] std::future<std::string> ListPop3Async(Net::StopToken stop = {}) const;

    /**
     * @brief Start the operation and report its outcome on the shared Net callback thread.
     * @param onComplete Owned callback for the completed outcome.
     * @param stop Optional cancellation token.
     * @return Future settled after the callback returns, carrying any operation or callback failure.
     */
    std::future<void> ListPop3WithCallback(
        AsyncCallback<std::string> onComplete,
        Net::StopToken stop = {}) const;

    /**
     * @brief Retrieve a POP3 message by its current mailbox number.
     * @param messageNumber Nonzero message number from the server's listing.
     * @param stop Optional cancellation token.
     * @return Raw message bytes.
     */
    [[nodiscard]] std::string FetchPop3(std::uint32_t messageNumber, Net::StopToken stop = {})
        const;

    /**
     * @brief Retrieve a POP3 message asynchronously.
     * @param messageNumber Nonzero message number from the server's listing.
     * @param stop Optional cancellation token.
     * @return Future for the raw message bytes.
     */
    [[nodiscard]] std::future<std::string> FetchPop3Async(
        std::uint32_t   messageNumber,
        Net::StopToken stop = {}) const;

    /**
     * @brief Start the operation and report its outcome on the shared Net callback thread.
     * @param messageNumber Nonzero message number from the server's listing.
     * @param onComplete Owned callback for the completed outcome.
     * @param stop Optional cancellation token.
     * @return Future settled after the callback returns, carrying any operation or callback failure.
     */
    std::future<void> FetchPop3WithCallback(
        std::uint32_t messageNumber,
        AsyncCallback<std::string> onComplete,
        Net::StopToken stop = {}) const;

#endif

private:

    /**
     * @brief Submit with the selected completion.
     * @param sender SMTP envelope sender copied before returning.
     * @param recipients SMTP envelope addresses copied before returning.
     * @param message Complete RFC 5322 message copied before returning.
     * @param stop Optional cancellation token.
     * @param completion Owned result endpoint.
     */
    void StartSend(
        std::string_view sender,
        std::span<const std::string_view> recipients,
        std::string_view message,
        Net::StopToken stop,
        Detail::Completion<void> completion) const;

    /**
     * @brief Submit with the selected completion.
     * @param stop Optional cancellation token.
     * @param completion Owned result endpoint.
     */
    void StartListImap(
        Net::StopToken stop,
        Detail::Completion<std::string> completion) const;

    /**
     * @brief Submit with the selected completion.
     * @param uid Nonzero message UID within the chosen mailbox.
     * @param mailbox Server mailbox name, copied before returning.
     * @param stop Optional cancellation token.
     * @param completion Owned result endpoint.
     */
    void StartFetchImap(
        std::uint32_t uid,
        std::string_view mailbox,
        Net::StopToken stop,
        Detail::Completion<std::string> completion) const;

    /**
     * @brief Submit with the selected completion.
     * @param stop Optional cancellation token.
     * @param completion Owned result endpoint.
     */
    void StartListPop3(
        Net::StopToken stop,
        Detail::Completion<std::string> completion) const;

    /**
     * @brief Submit with the selected completion.
     * @param messageNumber Nonzero message number from the server's listing.
     * @param stop Optional cancellation token.
     * @param completion Owned result endpoint.
     */
    void StartFetchPop3(
        std::uint32_t messageNumber,
        Net::StopToken stop,
        Detail::Completion<std::string> completion) const;


    /**
     * @brief Immutable account configuration shared with outstanding operations.
     */
    std::shared_ptr<const MailOptions> options_;
};

}  // namespace Net

#endif  // NXR_NET_PROTOCOL_MAIL_CLIENT_H
