/**
 * @file imap.cc
 * @brief Implements authenticated, read-only IMAP access to the INBOX snapshot.
 */

#include "../mailbox/mailbox.h"

#include <algorithm>
#include <charconv>

namespace XOS::Service::Detail {
namespace {

/**
 * @brief Check whether a sequence number or UID is included in an IMAP sequence set.
 * @param set Comma-separated numbers or ranges, with optional asterisk endpoints.
 * @param value Current sequence number or UID.
 * @param last Last existing sequence number or UID.
 * @return True when the current value is in a requested range.
 */
bool Includes(std::string_view set, std::uint32_t value, std::uint32_t last) {
    const auto parse = [last](std::string_view text) {
        if (text == "*") {
            return last;
        }
        std::uint32_t number = 0;
        if (!text.empty()) {
            const auto [end, error] =
                std::from_chars(text.data(), text.data() + text.size(), number);
            if (error == std::errc{} && end == text.data() + text.size()) {
                return number;
            }
        }
        return std::uint32_t{0};
    };
    while (!set.empty()) {
        const auto comma  = set.find(',');
        const auto range  = set.substr(0, comma);
        const auto colon  = range.find(':');
        const auto first  = parse(range.substr(0, colon));
        const auto second = colon == range.npos ? first : parse(range.substr(colon + 1));
        if (first != 0 && second != 0 && value >= std::min(first, second) &&
            value <= std::max(first, second)) {
            return true;
        }
        if (comma == set.npos) {
            break;
        }
        set.remove_prefix(comma + 1);
    }
    return false;
}

/**
 * @brief Serialize a bounded set of basic IMAP FETCH attributes.
 * @param messages Snapshot sorted by stable UID.
 * @param args Sequence set and requested attributes.
 * @param uid True to interpret the sequence set as UIDs.
 * @param output Destination for untagged FETCH results.
 * @return True if the requested result was supported and fits the output budget.
 */
bool Fetch(
    const std::vector<MailboxEntry>& messages,
    std::string_view                 args,
    bool                             uid,
    std::string&                     output) {
    std::string set;
    if (!NextMailToken(args, set) || args.empty()) {
        return false;
    }
    std::string request(args);
    std::ranges::transform(request, request.begin(), [](char ch) {
        return ch >= 'a' && ch <= 'z' ? static_cast<char>(ch - ('a' - 'A')) : ch;
    });
    const bool full = request.find("BODY[]") != request.npos ||
                      request.find("BODY.PEEK[]") != request.npos || MailEquals(request, " RFC822");
    const bool head = request.find("BODY[HEADER]") != request.npos ||
                      request.find("BODY.PEEK[HEADER]") != request.npos;
    const bool size       = request.find("RFC822.SIZE") != request.npos;
    const bool flags      = request.find("FLAGS") != request.npos;
    const bool includesId = uid || request.find("UID") != request.npos;
    if (!full && !head && !size && !flags && !includesId) {
        return false;
    }
    const auto  last = messages.empty() ? 0
                       : uid            ? messages.back().uid_
                                        : static_cast<std::uint32_t>(messages.size());
    std::string result;
    for (std::size_t index = 0; index < messages.size(); ++index) {
        const auto& message = messages[index];
        if (!Includes(set, uid ? message.uid_ : static_cast<std::uint32_t>(index + 1), last)) {
            continue;
        }
        result.append("* ")
            .append(std::to_string(index + 1))
            .append(" FETCH (UID ")
            .append(std::to_string(message.uid_));
        if (flags) {
            result.append(" FLAGS ()");
        }
        if (size) {
            result.append(" RFC822.SIZE ").append(std::to_string(message.data_.size()));
        }
        if (full || head) {
            auto data = std::string_view(message.data_);
            if (!full) {
                const auto end = data.find("\r\n\r\n");
                if (end != data.npos) {
                    data = data.substr(0, end + 4);
                }
            }
            if (result.size() > kMailboxReplyLimit ||
                data.size() > kMailboxReplyLimit - result.size()) {
                return false;
            }
            result
                .append(
                    head && !full                    ? " BODY[HEADER] {"
                    : MailEquals(request, " RFC822") ? " RFC822 {"
                                                     : " BODY[] {")
                .append(std::to_string(data.size()))
                .append("}\r\n")
                .append(data);
        }
        result.append(")\r\n");
        if (result.size() > kMailboxReplyLimit) {
            return false;
        }
    }
    output.append(result);
    return true;
}

/**
 * @brief Execute a tagged IMAP command against the authenticated snapshot.
 * @param state Login and INBOX state.
 * @param line Complete input command line.
 * @param output Destination for tagged and untagged responses.
 * @param auth Application mailbox callback.
 * @return True after a command terminates the connection.
 */
bool ImapCommand(
    MailboxState&                    state,
    std::string_view                 line,
    std::string&                     output,
    const EventLoop::MailboxHandler& auth) {
    std::string tag;
    std::string command;
    if (!NextMailToken(line, tag) || tag == "*" || tag == "+" || tag.size() > 128 ||
        std::ranges::any_of(tag, [](unsigned char ch) { return ch <= 32 || ch >= 127; }) ||
        !NextMailToken(line, command)) {
        output.append("* BAD Invalid command\r\n");
        return false;
    }
    std::string_view status = "OK Completed";
    bool             close  = false;
    if (MailEquals(command, "LOGOUT")) {
        output.append("* BYE Logging out\r\n");
        close = true;
    } else if (MailEquals(command, "CAPABILITY")) {
        output.append("* CAPABILITY IMAP4rev1\r\n");
    } else if (MailEquals(command, "NOOP")) {
        // NOOP is available before authentication.
    } else if (!state.messages_) {
        std::string user;
        std::string password;
        if (MailEquals(command, "LOGIN") && NextMailToken(line, user) &&
            NextMailToken(line, password) && line.find_first_not_of(' ') == line.npos) {
            state.messages_ = auth(user, password);
            if (!state.messages_) {
                status = "NO Login failed";
            }
        } else {
            status = "BAD Authenticate first";
        }
    } else if (MailEquals(command, "LIST") || MailEquals(command, "LSUB")) {
        output.append(MailEquals(command, "LIST") ? "* LIST" : "* LSUB")
            .append(" (\\HasNoChildren) \"/\" INBOX\r\n");
    } else if (
        MailEquals(command, "SELECT") || MailEquals(command, "EXAMINE") ||
        MailEquals(command, "STATUS")) {
        std::string mailbox;
        if (!NextMailToken(line, mailbox) || !MailEquals(mailbox, "INBOX")) {
            status = "NO No such mailbox";
        } else {
            const auto& messages = *state.messages_;
            // Widen UIDNEXT before incrementing so the wire value never wraps.
            const auto next =
                messages.empty() ? std::uint64_t{1} : std::uint64_t{messages.back().uid_} + 1;
            if (MailEquals(command, "STATUS")) {
                output.append("* STATUS INBOX (MESSAGES ")
                    .append(std::to_string(messages.size()))
                    .append(" RECENT 0 UIDNEXT ")
                    .append(std::to_string(next))
                    .append(" UIDVALIDITY 1 UNSEEN ")
                    .append(std::to_string(messages.size()))
                    .append(")\r\n");
            } else {
                state.selected_ = true;
                output.append("* FLAGS (\\Seen)\r\n* ")
                    .append(std::to_string(messages.size()))
                    .append(" EXISTS\r\n* 0 RECENT\r\n* OK [UIDVALIDITY 1] Stable UIDs\r\n")
                    .append("* OK [UIDNEXT ")
                    .append(std::to_string(next))
                    .append("] Next UID\r\n* OK [PERMANENTFLAGS ()] Read-only mailbox\r\n");
                status = "OK [READ-ONLY] INBOX selected";
            }
        }
    } else if (!state.selected_) {
        status = "BAD Select a mailbox first";
    } else if (MailEquals(command, "CLOSE") || MailEquals(command, "UNSELECT")) {
        state.selected_ = false;
    } else if (MailEquals(command, "CHECK")) {
        // The snapshot is read-only and has no changes to commit.
    } else {
        const bool uid = MailEquals(command, "UID");
        if (uid && !NextMailToken(line, command)) {
            status = "BAD Missing UID command";
        } else if (MailEquals(command, "FETCH")) {
            if (!Fetch(*state.messages_, line, uid, output)) {
                status = "NO Unsupported or oversized FETCH";
            }
        } else if (MailEquals(command, "SEARCH")) {
            std::string criteria;
            if (!NextMailToken(line, criteria) || !MailEquals(criteria, "ALL")) {
                status = "BAD Only SEARCH ALL is supported";
            } else {
                output.append("* SEARCH");
                for (std::size_t index = 0; index < state.messages_->size(); ++index) {
                    output.append(" ").append(
                        std::to_string(uid ? (*state.messages_)[index].uid_ : index + 1));
                    if (output.size() >= kMailboxReplyLimit) {
                        break;
                    }
                }
                output.append("\r\n");
            }
        } else {
            status = "BAD Unsupported command";
        }
    }
    output.append(tag).append(" ").append(status).append("\r\n");
    return close;
}

}  // namespace

/**
 * @brief Apply complete IMAP command lines and leave an incomplete line buffered.
 * @param state Per-session mailbox state.
 * @param input Unconsumed incoming bytes.
 * @param output Pending server responses.
 * @param auth Application authentication callback.
 * @return True after LOGOUT or a fatal session limit.
 */
bool ProcessImap(
    MailboxState&                    state,
    std::string&                     input,
    std::string&                     output,
    const EventLoop::MailboxHandler& auth) {
    std::size_t offset = 0;
    while (offset < input.size()) {
        const auto bytes = std::string_view(input).substr(offset);
        const auto end   = bytes.find("\r\n");
        if ((end == bytes.npos ? bytes.size() : end) > 4096 || output.size() > kMailboxReplyLimit) {
            output.append("* BYE Session limit exceeded\r\n");
            return true;
        }
        if (end == bytes.npos) {
            break;
        }
        if (ImapCommand(state, bytes.substr(0, end), output, auth)) {
            return true;
        }
        offset += end + 2;
    }
    input.erase(0, offset);
    return false;
}

}  // namespace XOS::Service::Detail
