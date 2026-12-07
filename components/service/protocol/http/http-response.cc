/**
 * @file http-response.cc
 * @brief Constructs standard HTTP responses for application handlers.
 */

#include "../../service.h"

namespace XOS::Service {

/**
 * @brief Build a text response with an explicit UTF-8 media type.
 * @param text Borrowed source text.
 * @param status Final response code.
 * @return Owned response passed directly to the HTTP serializer.
 */
HttpResponse HttpResponse::Text(std::string_view text, unsigned status) {
    return {std::string(text), status, {{"Content-Type", "text/plain; charset=utf-8"}}};
}

}  // namespace XOS::Service
