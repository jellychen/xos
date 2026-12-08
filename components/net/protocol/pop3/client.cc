/**
 * @file client.cc
 * @brief Lists and retrieves POP3 messages by number.
 */

#include "protocol/mail/client.h"
#include "core/completion.h"
#include "protocol/mail/transport.h"

namespace Net {

/**
 * @brief Retrieve a POP3 listing.
 * @param stop Optional cancellation token.
 * @return Raw message number and size lines.
 */
std::string MailClient::ListPop3(Net::StopToken stop) const {
    return ListPop3Async(stop).get();
}

/**
 * @brief Retrieve a POP3 listing asynchronously.
 * @param stop Optional cancellation token.
 * @return Future for raw message number and size lines.
 */
std::future<std::string> MailClient::ListPop3Async(Net::StopToken stop) const {
    return Detail::SubmitFuture<std::string>([&](auto completion) {
        StartListPop3(stop, std::move(completion));
    });
}

/**
 * @brief Submit the operation and dispatch its result on the shared Net callback thread.
 * @param onComplete Owned callback for the completed outcome.
 * @param stop Optional cancellation token.
 * @return Future for callback dispatch.
 */
std::future<void> MailClient::ListPop3WithCallback(
    AsyncCallback<std::string> onComplete,
    Net::StopToken stop) const {
    return Detail::SubmitCallback<std::string>(std::move(onComplete), [&](auto completion) {
        StartListPop3(stop, std::move(completion));
    });
}

/**
 * @brief Submit with the selected completion.
 * @param stop Optional cancellation token.
 * @param completion Owned result endpoint.
 */
void MailClient::StartListPop3(
    Net::StopToken stop,
    Detail::Completion<std::string> completion) const {
    Detail::ReceiveMail(options_, options_->pop3_url_, "pop3,pop3s", {}, stop)
        .Start(std::move(completion), Detail::Deadline(options_->timeout_), stop);
}

/**
 * @brief Retrieve a POP3 message by its current number.
 * @param messageNumber Nonzero message number.
 * @param stop Optional cancellation token.
 * @return Raw message bytes.
 */
std::string MailClient::FetchPop3(std::uint32_t messageNumber, Net::StopToken stop) const {
    return FetchPop3Async(messageNumber, stop).get();
}

/**
 * @brief Retrieve a POP3 message asynchronously.
 * @param messageNumber Nonzero message number.
 * @param stop Optional cancellation token.
 * @return Future for raw message bytes.
 */
std::future<std::string> MailClient::FetchPop3Async(
    std::uint32_t   messageNumber,
    Net::StopToken stop) const {
    return Detail::SubmitFuture<std::string>([&](auto completion) {
        StartFetchPop3(messageNumber, stop, std::move(completion));
    });
}

/**
 * @brief Submit the operation and dispatch its result on the shared Net callback thread.
 * @param messageNumber Nonzero message number from the server's listing.
 * @param onComplete Owned callback for the completed outcome.
 * @param stop Optional cancellation token.
 * @return Future for callback dispatch.
 */
std::future<void> MailClient::FetchPop3WithCallback(
    std::uint32_t messageNumber,
    AsyncCallback<std::string> onComplete,
    Net::StopToken stop) const {
    return Detail::SubmitCallback<std::string>(std::move(onComplete), [&](auto completion) {
        StartFetchPop3(messageNumber, stop, std::move(completion));
    });
}

/**
 * @brief Submit with the selected completion.
 * @param messageNumber Nonzero message number from the server's listing.
 * @param stop Optional cancellation token.
 * @param completion Owned result endpoint.
 */
void MailClient::StartFetchPop3(
    std::uint32_t messageNumber,
    Net::StopToken stop,
    Detail::Completion<std::string> completion) const {
    if (messageNumber == 0) {
        throw std::invalid_argument("POP3 message number must be nonzero");
    }
    Detail::ReceiveMail(
               options_, options_->pop3_url_, "pop3,pop3s", std::to_string(messageNumber), stop)
        .Start(std::move(completion), Detail::Deadline(options_->timeout_), stop);
}

}  // namespace Net
