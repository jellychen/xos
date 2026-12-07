/**
 * @file http-parser.h
 * @brief Tracks incremental HTTP framing across native reads.
 */

#ifndef XOS_SERVICE_HTTP_PARSER_H
#define XOS_SERVICE_HTTP_PARSER_H

#include "http-request.h"
#include "http-response.h"

namespace XOS::Service::Detail {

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

    HttpRequest request_;        ///< Decoded request and its accumulated body.
    std::size_t remaining_ = 0;  ///< Pending fixed-length or chunk payload bytes.
    std::size_t metadata_  = 0;  ///< Aggregate chunk framing bytes.
    unsigned    phase_     = 0;  ///< Header, fixed body, chunk line, chunk body, or trailer.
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
 * @brief Serialize a close-delimited HTTP exchange with explicit response framing.
 * @param response Borrowed response.
 * @param head True to send headers only.
 * @param version Version string accepted from the request.
 * @return Owned response bytes.
 */
[[nodiscard]] std::string
SerializeHttp(const HttpResponse& response, bool head, std::string_view version = "HTTP/1.1");

}  // namespace XOS::Service::Detail

#endif  // XOS_SERVICE_HTTP_PARSER_H
