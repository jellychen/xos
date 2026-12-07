#ifndef NXR_NET_PROTOCOL_HTTP_CURL_HEADERS_H
#define NXR_NET_PROTOCOL_HTTP_CURL_HEADERS_H

#include <curl/curl.h>

#include <memory>
#include <string>

namespace Net::Detail {

using CurlHeaders = std::unique_ptr<curl_slist, decltype(&curl_slist_free_all)>;

/** @brief Validate and append an outgoing field to libcurl's header list. */
void AppendHeader(CurlHeaders& headers, const std::string& name, const std::string& value);

}  // namespace Net::Detail

#endif  // NXR_NET_PROTOCOL_HTTP_CURL_HEADERS_H
