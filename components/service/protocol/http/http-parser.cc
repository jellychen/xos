/**
 * @file http-parser.cc
 * @brief Parses bounded HTTP/1.x requests and builds explicitly framed responses.
 */

#include "http-parser.h"

#include "common/strings/ascii.h"

#include <algorithm>
#include <charconv>

namespace XOS::Service::Detail {
namespace {

/**
 * @brief Total head or chunk metadata limit.
 */
constexpr std::size_t kHeaderLimit = 16 * 1024;
/**
 * @brief Maximum decoded HTTP body size.
 */
constexpr std::size_t kBodyLimit = 1024 * 1024;
/**
 * @brief HTTP line delimiter.
 */
constexpr std::string_view kLineEnd = "\r\n";

/**
 * @brief Check an HTTP token, such as a method or a field name.
 * @param token Borrowed characters.
 * @return True when the token is nonempty and syntactically valid.
 */
bool IsToken(std::string_view token) {
    return !token.empty() && std::ranges::all_of(token, [](unsigned char byte) {
        return (byte >= '0' && byte <= '9') || (byte >= 'A' && byte <= 'Z') ||
               (byte >= 'a' && byte <= 'z') ||
               std::string_view("!#$%&'*+-.^`_|~").find(static_cast<char>(byte)) !=
                   std::string_view::npos;
    });
}

/**
 * @brief Remove HTTP optional whitespace from both ends of a field value.
 * @param value Borrowed field value.
 * @return Trimmed view into the same field.
 */
std::string_view Trim(std::string_view value) {
    const auto first = value.find_first_not_of(" \t");
    return first == value.npos ? std::string_view{}
                               : value.substr(first, value.find_last_not_of(" \t") - first + 1);
}

/**
 * @brief Verify that a field value contains only permitted bytes.
 * @param value Borrowed byte string.
 * @return True for visible bytes, horizontal tabs and obs-text.
 */
bool IsFieldValue(std::string_view value) {
    return std::ranges::all_of(
        value, [](unsigned char byte) { return byte == '\t' || (byte >= 32 && byte != 127); });
}

/**
 * @brief Parse the request line and normalized header fields.
 * @param head Borrowed bytes ending at the last header value.
 * @param request Receives the parsed strings.
 * @return Zero on success or an HTTP error code.
 */
unsigned ParseHead(std::string_view head, HttpRequest& request) {
    const auto end    = head.find(kLineEnd);
    const auto line   = head.substr(0, end);
    const auto first  = line.find(' ');
    const auto second = first == line.npos ? line.npos : line.find(' ', first + 1);
    if (first == line.npos || second == line.npos) {
        return 400;
    }
    const auto method  = line.substr(0, first);
    const auto target  = line.substr(first + 1, second - first - 1);
    const auto version = line.substr(second + 1);
    if (!IsToken(method) || target.empty() ||
        std::ranges::any_of(target, [](unsigned char byte) { return byte <= 32 || byte >= 127; })) {
        return 400;
    }
    if (version != "HTTP/1.1" && version != "HTTP/1.0") {
        return 505;
    }
    request.method_  = method;
    request.target_  = target;
    request.version_ = version;

    if (end == head.npos) {
        head = {};
    } else {
        head.remove_prefix(end + kLineEnd.size());
    }
    while (!head.empty()) {
        const auto endOfField = head.find(kLineEnd);
        const auto field      = head.substr(0, endOfField);
        const auto colon      = field.find(':');
        if (colon == field.npos || !IsToken(field.substr(0, colon))) {
            return 400;
        }
        const auto value = Trim(field.substr(colon + 1));
        if (!IsFieldValue(value)) {
            return 400;
        }
        std::string name(field.substr(0, colon));
        std::ranges::transform(name, name.begin(), [](char byte) {
            return byte >= 'A' && byte <= 'Z' ? static_cast<char>(byte + ('a' - 'A')) : byte;
        });
        request.headers_.emplace_back(std::move(name), value);
        if (endOfField == head.npos) {
            break;
        }
        head.remove_prefix(endOfField + 2);
    }
    return 0;
}

/**
 * @brief Map common final status codes to their conventional reason phrases.
 * @param status HTTP status code.
 * @return Static phrase or an empty view when a phrase is unnecessary.
 */
std::string_view Reason(unsigned status) {
    switch (status) {
    case 200: return "OK";
    case 201: return "Created";
    case 204: return "No Content";
    case 301: return "Moved Permanently";
    case 302: return "Found";
    case 304: return "Not Modified";
    case 400: return "Bad Request";
    case 401: return "Unauthorized";
    case 403: return "Forbidden";
    case 404: return "Not Found";
    case 405: return "Method Not Allowed";
    case 413: return "Content Too Large";
    case 417: return "Expectation Failed";
    case 426: return "Upgrade Required";
    case 431: return "Request Header Fields Too Large";
    case 500: return "Internal Server Error";
    case 501: return "Not Implemented";
    case 505: return "HTTP Version Not Supported";
    default:  return {};
    }
}

}  // namespace

/**
 * @brief Parse one request incrementally and consume only its bytes.
 * @param input Unconsumed bytes from the stream.
 * @return Parser progress or final HTTP error as reported in the declaration.
 */
unsigned HttpParser::Parse(std::string& input) {
    if (phase_ == HttpPhase::HEAD) {
        const auto end = input.find("\r\n\r\n");
        if (end == input.npos) {
            return input.size() >= kHeaderLimit ? 431 : 0;
        }
        if (end + 4 > kHeaderLimit) {
            return 431;
        }
        if (const auto error = ParseHead(std::string_view(input).substr(0, end), request_)) {
            return error;
        }
        input.erase(0, end + 4);

        unsigned hosts          = 0;
        unsigned lengths        = 0;
        unsigned codings        = 0;
        unsigned expectations   = 0;
        bool     validHost      = true;
        bool     chunked        = false;
        bool     expectContinue = false;
        for (const auto& [name, value] : request_.headers_) {
            if (name == "host") {
                ++hosts;
                validHost = !value.empty() && value.find_first_of(" \t,") == value.npos;
            } else if (name == "content-length") {
                ++lengths;
                const auto [ptr, ec] =
                    std::from_chars(value.data(), value.data() + value.size(), remaining_);
                if (ec == std::errc::result_out_of_range || remaining_ > kBodyLimit) {
                    return 413;
                }
                if (ec != std::errc{} || ptr != value.data() + value.size()) {
                    return 400;
                }
            } else if (name == "transfer-encoding") {
                ++codings;
                chunked = Common::EqualsIgnoreAsciiCase(value, "chunked");
            } else if (name == "expect") {
                ++expectations;
                expectContinue = Common::EqualsIgnoreAsciiCase(value, "100-continue");
            }
        }
        if (hosts > 1 || (hosts == 1 && !validHost) ||
            (request_.version_ == "HTTP/1.1" && hosts != 1) || lengths > 1 ||
            (codings != 0 && (lengths != 0 || request_.version_ == "HTTP/1.0"))) {
            return 400;
        }
        if (codings != 0 && (codings != 1 || !chunked)) {
            return 501;
        }
        if (expectations != 0 &&
            (expectations != 1 || !expectContinue || request_.version_ == "HTTP/1.0")) {
            return 417;
        }
        phase_ = chunked ? HttpPhase::CHUNK_SIZE : HttpPhase::FIXED_BODY;
        if (expectContinue && (chunked || remaining_ > input.size())) {
            return 100;
        }
    }
    if (phase_ == HttpPhase::FIXED_BODY) {
        if (input.size() < remaining_) {
            return 0;
        }
        request_.body_.assign(input, 0, remaining_);
        input.erase(0, remaining_);
        return 200;
    }

    std::size_t consumed = 0;
    while (true) {
        const std::string_view bytes(input.data() + consumed, input.size() - consumed);
        if (phase_ == HttpPhase::CHUNK_BODY) {
            if (bytes.size() < remaining_ + 2) {
                break;
            }
            if (bytes.substr(remaining_, 2) != kLineEnd) {
                return 400;
            }
            request_.body_.append(bytes.substr(0, remaining_));
            consumed += remaining_ + 2;
            phase_ = HttpPhase::CHUNK_SIZE;
            continue;
        }
        const auto end = bytes.find(kLineEnd);
        if (end == bytes.npos) {
            if (bytes.size() > kHeaderLimit - metadata_) {
                return 431;
            }
            break;
        }
        if (end + 2 > kHeaderLimit - metadata_) {
            return 431;
        }
        metadata_ += end + 2;
        consumed += end + 2;
        const auto line = bytes.substr(0, end);
        if (phase_ == HttpPhase::TRAILERS) {
            if (line.empty()) {
                input.erase(0, consumed);
                return 200;
            }
            const auto colon = line.find(':');
            if (colon == line.npos || !IsToken(line.substr(0, colon)) ||
                !IsFieldValue(line.substr(colon + 1))) {
                return 400;
            }
            continue;
        }
        const auto digits = Trim(line.substr(0, line.find(';')));
        const auto [ptr, ec] =
            std::from_chars(digits.data(), digits.data() + digits.size(), remaining_, 16);
        if (ec == std::errc::result_out_of_range ||
            remaining_ > kBodyLimit - request_.body_.size()) {
            return 413;
        }
        if (ec != std::errc{} || ptr != digits.data() + digits.size() || !IsFieldValue(line)) {
            return 400;
        }
        phase_ = remaining_ == 0 ? HttpPhase::TRAILERS : HttpPhase::CHUNK_BODY;
    }
    input.erase(0, consumed);
    return 0;
}

/**
 * @brief Check for a token in a comma-separated HTTP field, including repeated fields.
 * @param request Borrowed HTTP request.
 * @param name Lowercase field name.
 * @param token Expected token.
 * @return True once a matching value is located.
 */
bool HasToken(const HttpRequest& request, std::string_view name, std::string_view token) {
    for (const auto& [key, value] : request.headers_) {
        if (key != name) {
            continue;
        }
        std::string_view list = value;
        while (!list.empty()) {
            const auto comma = list.find(',');
            if (Common::EqualsIgnoreAsciiCase(Trim(list.substr(0, comma)), token)) {
                return true;
            }
            if (comma == list.npos) {
                break;
            }
            list.remove_prefix(comma + 1);
        }
    }
    return false;
}

/**
 * @brief Build a final HTTP response and take ownership of its wire representation.
 * @param response Borrowed status, headers and entity bytes.
 * @param head Whether the request method is HEAD.
 * @param version HTTP version selected by the request.
 * @param keepAlive Whether the connection accepts another request.
 * @return Fully framed response.
 */
std::string SerializeHttp(
    const HttpResponse& response, bool head, std::string_view version, bool keepAlive) {
    const auto status = response.status_ >= 200 && response.status_ <= 599 ? response.status_ : 500;
    const bool bodyAllowed = status != 204 && status != 205 && status != 304;
    std::string output(version == "HTTP/1.0" ? "HTTP/1.0 " : "HTTP/1.1 ");
    output.append(std::to_string(status)).append(" ").append(Reason(status)).append(kLineEnd);
    output.append(keepAlive ? "Connection: keep-alive\r\n" : "Connection: close\r\n");
    if (bodyAllowed || status == 205) {
        output.append("Content-Length: ")
            .append(std::to_string(bodyAllowed ? response.body_.size() : 0))
            .append(kLineEnd);
    }
    for (const auto& [name, value] : response.headers_) {
        if (IsToken(name) && IsFieldValue(value) &&
            !Common::EqualsIgnoreAsciiCase(name, "content-length") &&
            !Common::EqualsIgnoreAsciiCase(name, "transfer-encoding") &&
            !Common::EqualsIgnoreAsciiCase(name, "connection")) {
            output.append(name).append(": ").append(value).append(kLineEnd);
        }
    }
    output.append(kLineEnd);
    if (bodyAllowed && !head) {
        output.append(response.body_);
    }
    return output;
}

}  // namespace XOS::Service::Detail
