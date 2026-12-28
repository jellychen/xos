/**
 * @file connection.cc
 * @brief Validate a user-supplied endpoint before adding any authorization header.
 */

#include "connection.h"

#include <algorithm>
#include <charconv>

namespace XOS::Sr3d::Detail::Ai {
namespace {

/**
 * @brief Validate an HTTPS or loopback URL and resolve the provider endpoint.
 * @param address Endpoint normalized in place on success.
 * @return True for an accepted endpoint without credentials or query strings.
 */
bool Normalize(std::string& address) {
    /*
     * Check the scheme and reject credentials, ambiguous paths and URL fragments.
     */
    const bool secure = address.starts_with("https://");
    if ((!secure && !address.starts_with("http://")) || address.size() > 2048 ||
        address.find_first_of("?#@\\") != std::string::npos ||
        std::ranges::any_of(address, [](unsigned char c) { return c <= 32 || c >= 127; })) {
        return false;
    }

    /*
     * Separate authority and port without treating IPv6 loopback colons as separators.
     */
    const auto start     = secure ? 8u : 7u;
    const auto end       = address.find('/', start);
    const auto authority = std::string_view(address).substr(start, end - start);
    const auto colon =
        authority.starts_with('[') ? authority.find(':', authority.find(']')) : authority.find(':');
    const auto host = authority.substr(0, colon);
    if (host.empty() ||
        (!secure && host != "127.0.0.1" && host != "localhost" && host != "[::1]")) {
        return false;
    }
    if (host != "[::1]" && std::ranges::any_of(host, [](unsigned char c) {
            return !(
                ('a' <= c && c <= 'z') || ('A' <= c && c <= 'Z') || ('0' <= c && c <= '9') ||
                c == '-' || c == '.');
        })) {
        return false;
    }
    if (colon != std::string_view::npos) {
        unsigned   port   = 0;
        const auto last   = authority.data() + authority.size();
        const auto parsed = std::from_chars(authority.data() + colon + 1, last, port);
        if (parsed.ptr != last || parsed.ec != std::errc{} || port == 0 || port > 65535) {
            return false;
        }
    }
    while (address.ends_with('/')) {
        address.pop_back();
    }
    if (address.size() == start + authority.size()) {
        address += "/v1";
    }
    if (!address.ends_with("/chat/completions") && !address.ends_with("/responses")) {
        address += "/chat/completions";
    }
    return true;
}

}

/**
 * @brief Remove surrounding whitespace without changing internal line breaks.
 * @param text Borrowed UTF-8 content.
 * @return Owned text, empty for whitespace-only input.
 */
std::string Trim(std::string_view text) {
    /*
     * Ignore only surrounding ASCII whitespace so internal formatting remains intact.
     */
    constexpr std::string_view kSpaces = " \r\t\n";
    const auto                 start   = text.find_first_not_of(kSpaces);
    if (start == std::string_view::npos) {
        return {};
    }
    return std::string(text.substr(start, text.find_last_not_of(kSpaces) - start + 1));
}

/**
 * @brief Validate settings before any authorization header is created.
 * @param previous Last applied settings used only for a matching endpoint.
 * @return Empty text on success or a static localization key.
 */
std::string_view Connection::Validate(const Connection& previous) {
    url_   = Trim(url_);
    model_ = Trim(model_);
    if (!Normalize(url_)) {
        return "@aiBadUrl";
    }
    if (model_.empty() || model_.size() > 256 ||
        std::ranges::any_of(model_, [](unsigned char c) { return c < 32 || c == 127; })) {
        return "@aiBadModel";
    }

    /*
     * A blank password is reusable only for the same normalized destination.
     */
    if (token_.empty() && url_ == previous.url_) {
        token_ = previous.token_;
    }
    if (token_.empty() || token_.size() > 4096 ||
        std::ranges::any_of(token_, [](unsigned char c) { return c <= 32 || c >= 127; })) {
        return "@aiBadToken";
    }
    return {};
}

}
