/**
 * @file pop3.cc
 * @brief Provides read-only POP3 access to application mailbox snapshots.
 */

#include "../mailbox/mailbox.h"

#include <charconv>

namespace XOS::Service::Detail {
namespace {

/**
 * @brief Serialize a POP3 retrieval response with dot-stuffed message lines.
 * @param output Pending data to extend.
 * @param data Mail body with CRLF line endings.
 * @param lines Maximum body lines, or size_t(-1) to send the complete message.
 * @return True when the complete reply fit the output budget.
 */
bool Retrieve(std::string& output, std::string_view data, std::size_t lines) {
    std::string result("+OK Message follows\r\n");
    bool        header = true;
    while (!data.empty() && (header || lines != 0)) {
        const auto end  = data.find("\r\n");
        const auto line = data.substr(0, end);
        if (line.size() + 6 > kMailboxReplyLimit - result.size()) {
            return false;
        }
        if (!line.empty() && line.front() == '.') {
            result.push_back('.');
        }
        result.append(line).append("\r\n");
        if (end == data.npos) {
            break;
        }
        data.remove_prefix(end + 2);
        if (!header) {
            --lines;
        } else if (line.empty()) {
            header = false;
        }
    }
    output.append(result).append(".\r\n");
    return true;
}

/**
 * @brief Parse a complete unsigned numeric POP3 argument.
 * @param input Borrowed argument.
 * @param number Output unsigned value.
 * @return True for nonempty complete decimal input.
 */
bool ReadNumber(std::string_view input, std::size_t& number) {
    if (input.empty()) {
        return false;
    }
    const auto [end, error] = std::from_chars(input.data(), input.data() + input.size(), number);
    return error == std::errc{} && end == input.data() + input.size();
}

/**
 * @brief Apply a complete POP3 command.
 * @param state Login and snapshot state.
 * @param line Complete command line without CRLF.
 * @param output Pending responses.
 * @param auth Application mailbox authentication callback.
 * @return True once QUIT succeeds.
 */
bool PopCommand(
    MailboxState&                    state,
    std::string_view                 line,
    std::string&                     output,
    const EventLoop::MailboxHandler& auth) {
    const auto split   = line.find(' ');
    const auto command = line.substr(0, split);
    const auto args    = split == line.npos ? std::string_view{} : line.substr(split + 1);
    if (MailEquals(command, "QUIT")) {
        output.append("+OK Closing connection\r\n");
        return true;
    }
    if (MailEquals(command, "CAPA")) {
        output.append("+OK Capabilities\r\nUSER\r\nUIDL\r\nTOP\r\n.\r\n");
    } else if (!state.messages_) {
        if (MailEquals(command, "USER") && !args.empty() && args.size() <= 256) {
            state.user_ = args;
            output.append("+OK Password required\r\n");
        } else if (MailEquals(command, "PASS") && !state.user_.empty()) {
            state.messages_ = auth(state.user_, args);
            output.append(state.messages_ ? "+OK Mailbox ready\r\n" : "-ERR Login failed\r\n");
        } else {
            output.append("-ERR Authenticate first\r\n");
        }
    } else {
        const auto& messages = *state.messages_;
        const bool  listing  = MailEquals(command, "LIST");
        const bool  uids     = MailEquals(command, "UIDL");
        if (MailEquals(command, "STAT")) {
            std::uint64_t size = 0;
            for (const auto& message : messages) {
                size += message.data_.size();
            }
            output.append("+OK ")
                .append(std::to_string(messages.size()))
                .append(" ")
                .append(std::to_string(size))
                .append("\r\n");
        } else if ((listing || uids) && args.empty()) {
            std::string result("+OK Listing follows\r\n");
            for (std::size_t index = 0;
                 index < messages.size() && result.size() <= kMailboxReplyLimit;
                 ++index) {
                result.append(std::to_string(index + 1))
                    .append(" ")
                    .append(
                        std::to_string(uids ? messages[index].uid_ : messages[index].data_.size()))
                    .append("\r\n");
            }
            if (result.size() <= kMailboxReplyLimit) {
                output.append(result).append(".\r\n");
            } else {
                output.append("-ERR Listing too large\r\n");
            }
        } else if (listing || uids || MailEquals(command, "RETR") || MailEquals(command, "TOP")) {
            std::size_t index = 0;
            std::size_t lines = static_cast<std::size_t>(-1);
            const bool  top   = MailEquals(command, "TOP");
            const auto  space = top ? args.find(' ') : args.npos;
            if (!ReadNumber(args.substr(0, space), index) || index == 0 ||
                index > messages.size() ||
                (top && (space == args.npos || !ReadNumber(args.substr(space + 1), lines)))) {
                output.append("-ERR Invalid message number\r\n");
            } else if (listing || uids) {
                const auto& message = messages[index - 1];
                output.append("+OK ")
                    .append(std::to_string(index))
                    .append(" ")
                    .append(std::to_string(uids ? message.uid_ : message.data_.size()))
                    .append("\r\n");
            } else if (!Retrieve(output, messages[index - 1].data_, lines)) {
                output.append("-ERR Message too large\r\n");
            }
        } else if (MailEquals(command, "NOOP") || MailEquals(command, "RSET")) {
            output.append("+OK\r\n");
        } else {
            output.append("-ERR Read-only mailbox\r\n");
        }
    }
    return false;
}

}  // namespace

/**
 * @brief Dispatch POP3 commands while retaining the final partial line.
 * @param state Login and snapshot state.
 * @param input Unconsumed incoming data.
 * @param output Queued responses.
 * @param auth Borrowed authentication callback.
 * @return True when the connection should close.
 */
bool ProcessPop3(
    MailboxState&                    state,
    std::string&                     input,
    std::string&                     output,
    const EventLoop::MailboxHandler& auth) {
    std::size_t offset = 0;
    while (offset < input.size()) {
        const auto bytes = std::string_view(input).substr(offset);
        const auto end   = bytes.find("\r\n");
        if ((end == bytes.npos ? bytes.size() : end) > 510 || output.size() > kMailboxReplyLimit) {
            output.append("-ERR Session limit exceeded\r\n");
            return true;
        }
        if (end == bytes.npos) {
            break;
        }
        if (PopCommand(state, bytes.substr(0, end), output, auth)) {
            return true;
        }
        offset += end + 2;
    }
    input.erase(0, offset);
    return false;
}

}  // namespace XOS::Service::Detail
