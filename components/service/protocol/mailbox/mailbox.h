/**
 * @file mailbox.h
 * @brief Shared state and line framing for IMAP and POP3.
 */

#ifndef XOS_SERVICE_MAILBOX_H
#define XOS_SERVICE_MAILBOX_H

#include "../../service.h"

namespace XOS::Service::Detail {

/**
 * @brief Holds read-only mailbox state and protocol login progress.
 */
struct MailboxState {
    /**
     * @brief Authenticated mailbox.
     */
    std::shared_ptr<const std::vector<MailboxEntry>> messages_;
    /**
     * @brief Pending POP3 USER argument.
     */
    std::string user_;
    /**
     * @brief IMAP INBOX selected for reads.
     */
    bool selected_ = false;
};

/**
 * @brief Check an ASCII command without regard to case.
 * @param value Borrowed command.
 * @param expected Expected keyword.
 * @return True for a matching keyword.
 */
bool MailEquals(std::string_view value, std::string_view expected);

/**
 * @brief Extract and consume the first atom or quoted string.
 * @param input In/out view of remaining command tokens.
 * @param token Output token with quoted escapes removed.
 * @return True on a complete token.
 */
bool NextMailToken(std::string_view& input, std::string& token);

/**
 * @brief Process complete commands from a POP3 stream.
 * @param state Login and snapshot state.
 * @param input Unconsumed stream data.
 * @param output Outgoing data.
 * @param auth Application mailbox callback.
 * @return True when the session should close after writing.
 */
bool ProcessPop3(
    MailboxState&                    state,
    std::string&                     input,
    std::string&                     output,
    const EventLoop::MailboxHandler& auth);

/**
 * @brief Process complete commands from an IMAP stream.
 * @param state Login, snapshot, and selection state.
 * @param input Unconsumed stream data.
 * @param output Outgoing data.
 * @param auth Application mailbox callback.
 * @return True when the session should close after writing.
 */
bool ProcessImap(
    MailboxState&                    state,
    std::string&                     input,
    std::string&                     output,
    const EventLoop::MailboxHandler& auth);

/**
 * @brief Per-reply budget.
 */
inline constexpr std::size_t kMailboxReplyLimit = 1024 * 1024;

}  // namespace XOS::Service::Detail

#endif  // XOS_SERVICE_MAILBOX_H
