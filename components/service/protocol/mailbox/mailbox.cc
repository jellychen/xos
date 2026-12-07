/**
 * @file mailbox.cc
 * @brief Implements ASCII line-token helpers shared by the two mailbox protocols.
 */

#include "mailbox.h"

#include "../../../../common/strings/ascii.h"

namespace XOS::Service::Detail {

/**
 * @brief Match an ASCII protocol keyword.
 * @param value Borrowed token.
 * @param expected ASCII keyword.
 * @return True when the token matches case-insensitively.
 */
bool MailEquals(std::string_view value, std::string_view expected) {
    return Common::EqualsIgnoreAsciiCase(value, expected);
}

/**
 * @brief Take one atom or quoted string from the input.
 * @param input Remaining command arguments.
 * @param token Clears and receives the decoded token.
 * @return True when a complete token was found.
 */
bool NextMailToken(std::string_view& input, std::string& token) {
    const auto first = input.find_first_not_of(' ');
    if (first == input.npos) {
        return false;
    }
    input.remove_prefix(first);
    token.clear();
    if (input.front() != '"') {
        const auto end = input.find(' ');
        token          = input.substr(0, end);
        input.remove_prefix(token.size());
        return !token.empty();
    }

    input.remove_prefix(1);
    bool escape = false;
    while (!input.empty()) {
        const auto byte = input.front();
        input.remove_prefix(1);
        if (escape) {
            token.push_back(byte);
            escape = false;
        } else if (byte == '"') {
            return input.empty() || input.front() == ' ';
        } else if (byte == '\\') {
            escape = true;
        } else {
            token.push_back(byte);
        }
    }
    return false;
}

}  // namespace XOS::Service::Detail
