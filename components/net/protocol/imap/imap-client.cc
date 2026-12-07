/**
 * @file imap-client.cc
 * @brief Lists IMAP mailboxes and retrieves messages by UID.
 */

#include "../mail/mail-client.h"
#include "../mail/mail-transport.h"

namespace Net {
namespace {

/**
 * @brief Percent-encode a mailbox as one IMAP URL component.
 * @param mailbox Server mailbox name.
 * @return Owning encoded component.
 * @throws std::invalid_argument If the mailbox contains a control byte.
 * @throws std::bad_alloc If libcurl cannot allocate the encoded mailbox.
 */
std::string EncodeMailbox(std::string_view mailbox) {
    Detail::ValidateField(mailbox);
    const std::unique_ptr<char, decltype(&curl_free)> encoded(
        curl_easy_escape(nullptr, mailbox.data(), static_cast<int>(mailbox.size())), curl_free);
    if (!encoded) {
        throw std::bad_alloc();
    }
    return encoded.get();
}

}  // namespace

/**
 * @brief Retrieve an IMAP mailbox listing.
 * @param stop Optional cancellation token.
 * @return Raw server LIST response lines.
 */
std::string MailClient::ListImap(Net::StopToken stop) const {
    return ListImapAsync(stop).get();
}

/**
 * @brief Retrieve an IMAP mailbox listing asynchronously.
 * @param stop Optional cancellation token.
 * @return Future for raw server LIST response lines.
 */
std::future<std::string> MailClient::ListImapAsync(Net::StopToken stop) const {
    return Detail::ReceiveMail(options_, options_->imap_url_, "imap,imaps", {}, stop)
        .Start(Detail::Deadline(options_->timeout_), stop);
}

/**
 * @brief Retrieve an IMAP message by mailbox and UID.
 * @param uid Nonzero UID within the selected mailbox.
 * @param mailbox Server mailbox name, borrowed until return.
 * @param stop Optional cancellation token.
 * @return Raw message bytes.
 */
std::string MailClient::FetchImap(std::uint32_t uid, std::string_view mailbox, Net::StopToken stop)
    const {
    return FetchImapAsync(uid, mailbox, stop).get();
}

/**
 * @brief Retrieve an IMAP message asynchronously.
 * @param uid Nonzero UID within the selected mailbox.
 * @param mailbox Server mailbox name, copied before returning.
 * @param stop Optional cancellation token.
 * @return Future for the raw message.
 */
std::future<std::string> MailClient::FetchImapAsync(
    std::uint32_t    uid,
    std::string_view mailbox,
    Net::StopToken  stop) const {
    if (uid == 0) {
        throw std::invalid_argument("IMAP UID must be nonzero");
    }
    if (mailbox.empty() || mailbox.size() > 4096) {
        throw std::invalid_argument("IMAP mailbox must have between 1 and 4096 bytes");
    }
    std::string path;
    if (!stop.stop_requested()) {
        try {
            path = EncodeMailbox(mailbox) + "/;UID=" + std::to_string(uid);
        } catch (...) {
            std::promise<std::string> rejected;
            auto                      result = rejected.get_future();
            rejected.set_exception(std::current_exception());
            return result;
        }
    }
    return Detail::ReceiveMail(options_, options_->imap_url_, "imap,imaps", std::move(path), stop)
        .Start(Detail::Deadline(options_->timeout_), stop);
}

}  // namespace Net
