/**
 * @file pop3-client.cc
 * @brief Lists and retrieves POP3 messages by number.
 */

#include "../mail/mail-client.h"
#include "../mail/mail-transport.h"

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
    return Detail::ReceiveMail(options_, options_->pop3_url_, "pop3,pop3s", {}, stop)
        .Start(Detail::Deadline(options_->timeout_), stop);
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
    if (messageNumber == 0) {
        throw std::invalid_argument("POP3 message number must be nonzero");
    }
    return Detail::ReceiveMail(
               options_, options_->pop3_url_, "pop3,pop3s", std::to_string(messageNumber), stop)
        .Start(Detail::Deadline(options_->timeout_), stop);
}

}  // namespace Net
