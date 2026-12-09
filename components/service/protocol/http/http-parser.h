/**
 * @file http-parser.h
 * @brief Tracks incremental HTTP framing across native reads.
 */

#ifndef XOS_SERVICE_HTTP_PARSER_H
#define XOS_SERVICE_HTTP_PARSER_H

#include "../../service.h"

namespace XOS::Service::Detail {

/**
 * @brief Identifies the next HTTP framing element expected from the stream.
 */
enum class HttpPhase {
    /**
     * @brief Request line and header fields.
     */
    HEAD,
    /**
     * @brief Body delimited by Content-Length.
     */
    FIXED_BODY,
    /**
     * @brief Hexadecimal size line for the next transfer chunk.
     */
    CHUNK_SIZE,
    /**
     * @brief Transfer chunk payload followed by CRLF.
     */
    CHUNK_BODY,
    /**
     * @brief Trailers terminated by an empty line.
     */
    TRAILERS,
};

/**
 * @brief Collect one bounded HTTP request and leave any upgraded protocol bytes unread.
 */
struct HttpParser {
    /**
     * @brief Advance the parser using the current input buffer.
     * @param input Bytes not yet consumed, shortened as parsing advances.
     * @return Zero for incomplete input, 100 for Continue, 200 for complete, or an HTTP error.
     */
    unsigned Parse(std::string& input);

    /**
     * @brief Decoded request and its accumulated body.
     */
    HttpRequest request_;
    /**
     * @brief Pending fixed-length or chunk payload bytes.
     */
    std::size_t remaining_ = 0;
    /**
     * @brief Aggregate chunk framing bytes.
     */
    std::size_t metadata_ = 0;
    /**
     * @brief Header, fixed body, chunk line, chunk body, or trailer.
     */
    HttpPhase phase_ = HttpPhase::HEAD;
};

/**
 * @brief Check for a case-insensitive token in all instances of a list header.
 * @param request Borrowed request.
 * @param name Lowercase header name.
 * @param token Lowercase token to match.
 * @return True when a list element matches.
 */
[[nodiscard]] bool
HasToken(const HttpRequest& request, std::string_view name, std::string_view token);

/**
 * @brief Serialize an HTTP response with explicit message framing.
 * @param response Borrowed response.
 * @param head True to send headers only.
 * @param version Version string accepted from the request.
 * @param keepAlive Whether the HTTP/1.1 connection can accept another request.
 * @return Owned response bytes.
 */
[[nodiscard]] std::string
SerializeHttp(
    const HttpResponse& response,
    bool                head,
    std::string_view    version = "HTTP/1.1",
    bool                keepAlive = false);

}  // namespace XOS::Service::Detail

#endif  // XOS_SERVICE_HTTP_PARSER_H
