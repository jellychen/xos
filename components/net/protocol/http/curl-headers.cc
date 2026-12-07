#include "curl-headers.h"
#include "http-fields.h"

namespace Net::Detail {

void AppendHeader(CurlHeaders& headers, const std::string& name, const std::string& value) {
    ValidateHeader(name, value);
    // libcurl uses a trailing semicolon to send a field with an empty value.
    const auto field = value.empty() ? name + ";" : name + ": " + value;
    auto* updated = curl_slist_append(headers.get(), field.c_str());
    if (!updated) {
        throw std::bad_alloc();
    }
    if (!headers) {
        headers.reset(updated);
    }
}

}  // namespace Net::Detail
