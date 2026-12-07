/**
 * @file smtp.cc
 * @brief Receives bounded SMTP transactions and hands completed messages to the host application.
 */

#include "smtp.h"

#include "../../../../common/strings/ascii.h"

#include <algorithm>
#include <charconv>

namespace XOS::Service::Detail {
namespace {

/**
 * @brief Advertised SMTP SIZE limit.
 */
constexpr std::size_t kMailLimit = 10 * 1024 * 1024;
/**
 * @brief Maximum recipients per transaction.
 */
constexpr std::size_t kMaxRecipients = 100;

/**
 * @brief Check a case-insensitive SMTP command or keyword.
 * @param value Borrowed client token.
 * @param keyword Expected ASCII spelling.
 * @return True if the complete token matches.
 */
bool Is(std::string_view value, std::string_view keyword) {
    return Common::EqualsIgnoreAsciiCase(value, keyword);
}

/**
 * @brief Read a bracketed SMTP path, preserving case and quoted local parts.
 * @param value Command arguments.
 * @param prefix Required TO: or FROM: prefix.
 * @param address Unbracketed envelope address on success.
 * @param parameters Remaining command parameters on success.
 * @return True if a syntactically safe bracketed path was found.
 */
bool ReadPath(
    std::string_view  value,
    std::string_view  prefix,
    std::string_view& address,
    std::string_view& parameters) {
    if (!Is(value.substr(0, prefix.size()), prefix)) {
        return false;
    }
    value.remove_prefix(prefix.size());
    const auto first = value.find_first_not_of(' ');
    if (first == value.npos || value[first] != '<') {
        return false;
    }
    value.remove_prefix(first + 1);
    bool quoted  = false;
    bool escaped = false;
    for (std::size_t index = 0; index < value.size() && index <= 254; ++index) {
        const auto byte = static_cast<unsigned char>(value[index]);
        if (byte < 32 || byte >= 127 || (!quoted && (byte == ' ' || byte == '<'))) {
            return false;
        }
        if (!quoted && byte == '>') {
            address    = value.substr(0, index);
            parameters = value.substr(index + 1);
            return parameters.empty() || parameters.front() == ' ';
        }
        if (escaped) {
            escaped = false;
        } else if (quoted && byte == '\\') {
            escaped = true;
        } else if (byte == '"') {
            quoted = !quoted;
        }
    }
    return false;
}

/**
 * @brief Validate the optional SIZE extension for a MAIL command.
 * @param parameters Borrowed ESMTP parameters after the path.
 * @return SMTP error code, or zero on success.
 */
unsigned ReadSize(std::string_view parameters) {
    const auto start = parameters.find_first_not_of(' ');
    if (start == parameters.npos) {
        return 0;
    }
    parameters.remove_prefix(start);
    if (!Is(parameters.substr(0, 5), "SIZE=")) {
        return 555;
    }
    parameters.remove_prefix(5);
    std::size_t size = 0;
    const auto [end, error] =
        std::from_chars(parameters.data(), parameters.data() + parameters.size(), size);
    if (error == std::errc::result_out_of_range || size > kMailLimit) {
        return 552;
    }
    return error == std::errc{} && end == parameters.data() + parameters.size() ? 0 : 501;
}

/**
 * @brief Discard the envelope while keeping the current SMTP greeting state.
 * @param state Active SMTP session.
 */
void Reset(SmtpState& state) {
    state.message_  = {};
    state.sender_   = false;
    state.data_     = false;
    state.rejected_ = false;
    state.discard_  = false;
}

/**
 * @brief Apply a single complete SMTP command.
 * @param state Active SMTP transaction.
 * @param line Command line without CRLF.
 * @param output Pending replies.
 * @param filter Optional application recipient filter.
 * @return True on QUIT after its reply has been queued.
 */
bool Command(
    SmtpState&                        state,
    std::string_view                  line,
    std::string&                      output,
    const EventLoop::RecipientFilter& filter) {
    const auto split = line.find(' ');
    const auto verb  = line.substr(0, split);
    const auto args  = split == line.npos ? std::string_view{} : line.substr(split + 1);
    if (Is(verb, "QUIT")) {
        output.append("221 Closing connection\r\n");
        return true;
    }
    if (Is(verb, "EHLO") || Is(verb, "HELO")) {
        if (args.empty() || std::ranges::any_of(args, [](unsigned char byte) {
                return byte <= 32 || byte >= 127;
            })) {
            output.append("501 Missing or invalid client name\r\n");
        } else {
            Reset(state);
            state.greeted_ = true;
            output.append(
                Is(verb, "EHLO") ? "250-localhost\r\n250-SIZE 10485760\r\n250 8BITMIME\r\n"
                                 : "250 localhost\r\n");
        }
    } else if (Is(verb, "NOOP") || Is(verb, "RSET")) {
        if (Is(verb, "RSET")) {
            Reset(state);
        }
        output.append("250 OK\r\n");
    } else if (Is(verb, "MAIL") || Is(verb, "RCPT")) {
        const bool       mail = Is(verb, "MAIL");
        std::string_view address;
        std::string_view parameters;
        if (!state.greeted_ || (mail ? state.sender_ : !state.sender_)) {
            output.append("503 Bad command sequence\r\n");
        } else if (
            !ReadPath(args, mail ? "FROM:" : "TO:", address, parameters) ||
            (!mail && address.empty())) {
            output.append("501 Invalid envelope path\r\n");
        } else if (mail) {
            // 8BITMIME clients may request BODY=8BITMIME in addition to SIZE.
            const auto body          = parameters.rfind(' ');
            auto       sizeParameter = parameters;
            if (body != parameters.npos && (Is(parameters.substr(body + 1), "BODY=8BITMIME") ||
                                            Is(parameters.substr(body + 1), "BODY=7BIT"))) {
                sizeParameter = parameters.substr(0, body);
            }
            const auto code = ReadSize(sizeParameter);
            if (code != 0) {
                output.append(
                    code == 552   ? "552 Message too large\r\n"
                    : code == 555 ? "555 Unsupported parameter\r\n"
                                  : "501 Invalid SIZE parameter\r\n");
            } else {
                state.message_.sender_ = address;
                state.sender_          = true;
                output.append("250 Sender accepted\r\n");
            }
        } else if (parameters.find_first_not_of(' ') != parameters.npos) {
            output.append("555 Unsupported parameter\r\n");
        } else if (state.message_.recipients_.size() >= kMaxRecipients) {
            output.append("452 Too many recipients\r\n");
        } else if (filter && !filter(address)) {
            output.append("550 Recipient unavailable\r\n");
        } else {
            state.message_.recipients_.emplace_back(address);
            output.append("250 Recipient accepted\r\n");
        }
    } else if (Is(verb, "DATA")) {
        if (!args.empty() || state.message_.recipients_.empty()) {
            output.append("503 RCPT required before DATA\r\n");
        } else {
            output.append("354 End data with <CRLF>.<CRLF>\r\n");
            state.data_ = true;
        }
    } else {
        output.append("502 Command not implemented\r\n");
    }
    return false;
}

}  // namespace

/**
 * @brief Process complete command or message lines without losing pipelined bytes.
 * @param state Active transaction.
 * @param input Borrowed pending data, consumed through complete lines.
 * @param output SMTP response bytes to append.
 * @param handler Application callback for a complete message.
 * @param filter Optional recipient policy.
 * @return True when the transport should close after sending its replies.
 */
bool ProcessSmtp(
    SmtpState&                        state,
    std::string&                      input,
    std::string&                      output,
    const EventLoop::MailHandler&     handler,
    const EventLoop::RecipientFilter& filter) {
    std::size_t offset = 0;
    while (offset < input.size()) {
        const auto bytes = std::string_view(input).substr(offset);
        const auto end   = bytes.find("\r\n");
        if (end == bytes.npos) {
            if (!state.data_ && bytes.size() >= 512) {
                output.append("500 Command line too long\r\n");
                input.clear();
                return true;
            }
            if (state.data_ && (state.discard_ || bytes.size() > 999)) {
                state.rejected_ = true;
                state.discard_  = true;
                offset += bytes.size() - (bytes.back() == '\r' ? 1 : 0);
            }
            break;
        }
        auto line = bytes.substr(0, end);
        offset += end + 2;
        if (state.data_) {
            if (state.discard_) {
                state.discard_ = false;
            } else if (line == ".") {
                if (state.rejected_) {
                    output.append("552 Message exceeds server limits\r\n");
                } else {
                    output.append(
                        handler(state.message_) ? "250 Message accepted\r\n"
                                                : "550 Delivery rejected\r\n");
                }
                Reset(state);
            } else if (!state.rejected_) {
                if (!line.empty() && line.front() == '.') {
                    line.remove_prefix(1);
                }
                if (line.size() > 998 ||
                    line.size() + 2 > kMailLimit - state.message_.data_.size()) {
                    state.rejected_ = true;
                    state.message_.data_.clear();
                } else {
                    state.message_.data_.append(line).append("\r\n");
                }
            }
        } else if (line.size() > 510) {
            output.append("500 Command line too long\r\n");
        } else if (Command(state, line, output, filter)) {
            input.clear();
            return true;
        }
    }
    input.erase(0, offset);
    return false;
}

}  // namespace XOS::Service::Detail
