/**
 * @file url.cc
 * @brief Parses HTTP and WebSocket URLs and assembles query parameters.
 */

#include "url.h"
#include "curl-support.h"
#include "error.h"
#include "protocol/http/request-url.h"
#include "common/strings/ascii.h"

#include <curl/curl.h>

#include <charconv>
#include <memory>
#include <stdexcept>
#include <string_view>

namespace Net {
namespace {

using UrlHandle = std::unique_ptr<CURLU, decltype(&curl_url_cleanup)>;

/**
 * @brief Check the result of a libcurl URL operation.
 * @param code URL API result.
 * @throws std::invalid_argument If the URL API rejected the input.
 */
void CheckUrl(CURLUcode code) {
    if (code != CURLUE_OK) {
        throw std::invalid_argument(
            "Invalid URL (libcurl code " + std::to_string(static_cast<int>(code)) + ")");
    }
}

/**
 * @brief Copy one normalized component from a libcurl URL.
 * @param url Borrowed parsed URL handle.
 * @param part Component to retrieve.
 * @param absent Error code that represents an omitted optional component.
 * @param flags URL API flags used to retrieve the component.
 * @return Owned component or an empty value for the configured absent result.
 */
std::string UrlPart(
    CURLU* url, CURLUPart part, CURLUcode absent = CURLUE_OK, unsigned int flags = 0) {
    char*      value = nullptr;
    const auto code  = curl_url_get(url, part, &value, flags);
    if (code != CURLUE_OK && code == absent) {
        return {};
    }
    CheckUrl(code);
    const std::unique_ptr<char, decltype(&curl_free)> result(value, curl_free);
    return result.get();
}

/**
 * @brief Parse a null-terminated absolute URL using libcurl.
 * @param url URL text with percent escapes preserved.
 * @return Owning parsed URL handle.
 * @throws Error If the requested Net scheme is unavailable in libcurl.
 * @throws std::invalid_argument If the URL contains a null byte or fails libcurl parsing.
 * @throws std::bad_alloc If libcurl cannot allocate the URL handle.
 */
UrlHandle ParseUrl(const std::string& url) {
    if (url.find('\0') != std::string::npos) {
        throw std::invalid_argument("URL contains a null byte");
    }
    UrlHandle parsed(curl_url(), curl_url_cleanup);
    if (!parsed) {
        throw std::bad_alloc();
    }
    const auto result = curl_url_set(parsed.get(), CURLUPART_URL, url.c_str(), 0);
    if (result == CURLUE_UNSUPPORTED_SCHEME) {
        /*
         * Only recognized Net schemes indicate a missing backend. Other schemes
         * remain invalid user input.
         */
        const auto scheme = std::string_view(url).substr(0, url.find(':'));
        for (const auto* name : {"http", "https", "ws", "wss"}) {
            if (XOS::Common::EqualsIgnoreAsciiCase(scheme, name)) {
                throw Error(ErrorKind::UNSUPPORTED, "The linked libcurl lacks the URL scheme");
            }
        }
    }
    CheckUrl(result);
    return parsed;
}

/**
 * @brief Parse an absolute URL restricted to the HTTP client schemes.
 * @param url Absolute HTTP or HTTPS URL.
 * @return Owning parsed URL handle.
 * @throws std::invalid_argument If parsing fails or the URL uses another scheme.
 */
UrlHandle ParseHttpUrl(const std::string& url) {
    auto       parsed = ParseUrl(url);
    const auto scheme = UrlPart(parsed.get(), CURLUPART_SCHEME);
    if (scheme != "http" && scheme != "https") {
        throw std::invalid_argument("The URL scheme must be HTTP or HTTPS");
    }
    return parsed;
}

/**
 * @brief Append bytes percent-encoded for an ordinary query component.
 * @param query Output query buffer.
 * @param value Bytes to encode.
 */
void AppendEncoded(std::string& query, std::string_view value) {
    constexpr std::string_view kUnreserved =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-._~";
    constexpr char kHexDigits[] = "0123456789ABCDEF";
    for (const unsigned char byte : value) {
        if (kUnreserved.find(static_cast<char>(byte)) != std::string_view::npos) {
            query.push_back(static_cast<char>(byte));
        } else {
            query.push_back('%');
            query.push_back(kHexDigits[byte >> 4]);
            query.push_back(kHexDigits[byte & 0x0f]);
        }
    }
}

}  // namespace

/**
 * @brief Parse an absolute URL using HTTP, HTTPS, WS or WSS.
 * @param value URL text with any percent-encoded components preserved.
 * @throws std::invalid_argument if the URL is invalid or uses another scheme.
 */
Url::Url(std::string_view value) {
    Detail::InitializeCurl();
    auto parsed = ParseUrl(std::string(value));
    url_        = UrlPart(parsed.get(), CURLUPART_URL);
    scheme_     = UrlPart(parsed.get(), CURLUPART_SCHEME);
    if (scheme_ != "http" && scheme_ != "https" && scheme_ != "ws" && scheme_ != "wss") {
        throw std::invalid_argument("The URL scheme must be HTTP, HTTPS, WS or WSS");
    }
    host_           = UrlPart(parsed.get(), CURLUPART_HOST);
    path_           = UrlPart(parsed.get(), CURLUPART_PATH);
    query_          = UrlPart(parsed.get(), CURLUPART_QUERY, CURLUE_NO_QUERY);
    fragment_       = UrlPart(parsed.get(), CURLUPART_FRAGMENT, CURLUE_NO_FRAGMENT);
    const auto port = UrlPart(parsed.get(), CURLUPART_PORT, CURLUE_NO_PORT);
    if (!port.empty()) {
        std::uint16_t result{};
        const auto [end, error] = std::from_chars(port.data(), port.data() + port.size(), result);
        if (error != std::errc{} || end != port.data() + port.size()) {
            throw std::invalid_argument("Invalid URL port");
        }
        port_ = result;
    }
}

/**
 * @brief Borrow the complete URL rendered by libcurl.
 * @return View valid while this URL value is alive and unchanged.
 */
std::string_view Url::String() const noexcept {
    return url_;
}

/**
 * @brief Borrow the URL scheme.
 * @return View valid while this URL value is alive and unchanged.
 */
std::string_view Url::Scheme() const noexcept {
    return scheme_;
}

/**
 * @brief Borrow the URL host.
 * @return View valid while this URL value is alive and unchanged.
 */
std::string_view Url::Host() const noexcept {
    return host_;
}

/**
 * @brief Return the explicit port, if the URL contains one.
 * @return Explicit numeric port, or an empty optional.
 */
std::optional<std::uint16_t> Url::Port() const noexcept {
    return port_;
}

/**
 * @brief Borrow the URL path.
 * @return View valid while this URL value is alive and unchanged.
 */
std::string_view Url::Path() const noexcept {
    return path_;
}

/**
 * @brief Borrow the percent-encoded query without its leading question mark.
 * @return Query view, or an empty view when no query was supplied.
 */
std::string_view Url::Query() const noexcept {
    return query_;
}

/**
 * @brief Borrow the fragment without its leading hash.
 * @return Fragment view, or an empty view when absent.
 */
std::string_view Url::Fragment() const noexcept {
    return fragment_;
}

namespace Detail {

/**
 * @brief Resolve a Location and enforce the scheme and origin policy for this hop.
 * @param current Current absolute HTTP(S) URL.
 * @param location Absolute or relative Location field value.
 * @param allowCrossOrigin Whether a different origin is permitted.
 * @return Resolved URL without user information, or empty if disallowed.
 */
std::optional<HttpRedirect> ResolveHttpRedirect(
    const std::string& current, const std::string& location, bool allowCrossOrigin) {
    if (location.find('\0') != std::string::npos) {
        throw std::invalid_argument("Redirect URL contains a null byte");
    }
    const auto source = ParseHttpUrl(current);
    const UrlHandle target(curl_url_dup(source.get()), curl_url_cleanup);
    if (!target) {
        throw std::bad_alloc();
    }
    CheckUrl(curl_url_set(
        target.get(), CURLUPART_URL, location.c_str(), CURLU_URLENCODE | CURLU_ALLOW_SPACE));
    const auto sourceScheme = UrlPart(source.get(), CURLUPART_SCHEME);
    const auto targetScheme = UrlPart(target.get(), CURLUPART_SCHEME);
    if ((targetScheme != "http" && targetScheme != "https") ||
        (sourceScheme == "https" && targetScheme != "https")) {
        return std::nullopt;
    }
    const auto sameOrigin = sourceScheme == targetScheme &&
        UrlPart(source.get(), CURLUPART_PORT, CURLUE_OK, CURLU_DEFAULT_PORT) ==
            UrlPart(target.get(), CURLUPART_PORT, CURLUE_OK, CURLU_DEFAULT_PORT) &&
        XOS::Common::EqualsIgnoreAsciiCase(
            UrlPart(source.get(), CURLUPART_HOST), UrlPart(target.get(), CURLUPART_HOST)) &&
        UrlPart(source.get(), CURLUPART_ZONEID, CURLUE_NO_ZONEID) ==
            UrlPart(target.get(), CURLUPART_ZONEID, CURLUE_NO_ZONEID);
    if (!allowCrossOrigin && !sameOrigin) {
        return std::nullopt;
    }
    CheckUrl(curl_url_set(target.get(), CURLUPART_USER, nullptr, 0));
    CheckUrl(curl_url_set(target.get(), CURLUPART_PASSWORD, nullptr, 0));
    return HttpRedirect{UrlPart(target.get(), CURLUPART_URL, CURLUE_OK, CURLU_GET_EMPTY),
                        sameOrigin};
}

/**
 * @brief Validate an HTTP base URL and normalize its trailing slash.
 * @param url Absolute URL or request path accepted by this operation.
 * @return Validated base prefix or an empty string for absolute-only requests.
 * @throws std::invalid_argument If the base cannot prefix HTTP(S) requests.
 */
std::string NormalizeBaseUrl(const std::string& url) {
    if (url.empty()) {
        return {};
    }
    if (url.find_first_of("?#") != std::string::npos) {
        throw std::invalid_argument("The base URL cannot contain a query or fragment");
    }
    auto parsed = ParseHttpUrl(url);
    auto base   = UrlPart(parsed.get(), CURLUPART_URL);
    if (!base.ends_with('/')) {
        base.push_back('/');
    }
    return base;
}

/**
 * @brief Resolve a request URL and append percent-encoded query values.
 * @param base Normalized base URL for joining relative paths.
 * @param url Absolute URL or request path accepted by this operation.
 * @param params Ordered query names and values to append.
 * @return Resolved and encoded absolute HTTP(S) URL.
 * @throws std::invalid_argument If the URL cannot be resolved as an HTTP(S) request.
 */
std::string RequestUrl(const std::string& base, const std::string& url, const QueryParams& params) {
    const auto separator = url.find_first_of(":/?#");
    const bool absolute  = separator != std::string::npos && url[separator] == ':';
    if (!absolute && base.empty()) {
        throw std::invalid_argument("A relative URL requires a base URL");
    }
    std::string combined;
    if (!absolute && url.starts_with("//")) {
        combined = base.substr(0, base.find(':') + 1) + url;
    } else if (!absolute) {
        std::string_view path(url);
        if (path.starts_with('/')) {
            path.remove_prefix(1);
        }
        combined = base;
        combined.append(path);
    }
    const auto parsed = ParseHttpUrl(absolute ? url : combined);
    auto resolved = UrlPart(parsed.get(), CURLUPART_URL);
    if (params.empty()) {
        return resolved;
    }

    // Append the encoded bytes after rendering the validated URL so curl versions
    // agree on the wire representation of the added parameters.
    const auto withoutFragment = std::string_view(resolved).substr(0, resolved.find('#'));
    std::string query;
    if (withoutFragment.find('?') == std::string_view::npos) {
        query.push_back('?');
    } else if (!withoutFragment.ends_with('&')) {
        query.push_back('&');
    }
    for (const auto& [key, value] : params) {
        AppendEncoded(query, key);
        query.push_back('=');
        AppendEncoded(query, value);
        query.push_back('&');
    }
    query.pop_back();
    resolved.insert(withoutFragment.size(), query);
    return resolved;
}

}  // namespace Detail
}  // namespace Net
