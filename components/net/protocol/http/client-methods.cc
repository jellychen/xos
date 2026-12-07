/**
 * @file client-methods.cc
 * @brief Shared convenience methods for HTTP requests.
 */

#include "client.h"
#include "http-completion.h"
#include "http-fields.h"

#include <common/json/codec.h>

namespace Net {
namespace {

/**
 * @brief Supply the JSON content type unless the caller specified one.
 * @param options Request options to update.
 */
void SetJsonContentType(RequestOptions& options) {
    if (Detail::FindHeader(options.headers_, "Content-Type") == options.headers_.end()) {
        options.headers_.emplace_back("Content-Type", "application/json");
    }
}

}  // namespace

/**
 * @brief Execute an HTTP request and wait for the response.
 * @param method HTTP method.
 * @param url Absolute HTTP(S) URL or a path relative to the client's base URL.
 * @param body Raw request bytes. GET and HEAD require an empty body.
 * @param options Request headers, query parameters and overrides.
 * @return The completed response.
 * @throws Error If the request fails or its status is rejected by policy.
 * @throws std::invalid_argument If the request URL, headers, timeout or method is invalid.
 */
Response Client::Request(
    Method           method,
    std::string_view url,
    std::string_view body,
    RequestOptions   options) {
    return RequestAsync(method, url, body, std::move(options)).get();
}

/**
 * @brief Submit an HTTP GET and dispatch its result.
 * @param url Absolute URL or relative request path.
 * @param callbacks Optional success and error handlers.
 * @param options Headers, query parameters and overrides.
 * @return Dispatch completion future.
 * @throws Error If the shared HTTP callback budget is full.
 */
std::future<void>
Client::GetWithCallbacks(std::string_view url, RequestCallbacks callbacks, RequestOptions options) {
    return RequestWithCallbacks(Method::GET, url, std::move(callbacks), {}, std::move(options));
}

/**
 * @brief Submit an HTTP POST with a raw body and dispatch its result.
 * @param url Absolute URL or relative request path.
 * @param body Raw request bytes.
 * @param callbacks Optional success and error handlers.
 * @param options Headers, query parameters and overrides.
 * @return Dispatch completion future.
 * @throws Error If the shared HTTP callback budget is full.
 */
std::future<void> Client::PostWithCallbacks(
    std::string_view url,
    std::string_view body,
    RequestCallbacks callbacks,
    RequestOptions   options) {
    return RequestWithCallbacks(Method::POST, url, std::move(callbacks), body, std::move(options));
}

/**
 * @brief Submit a JSON POST and dispatch its result.
 * @param url Absolute URL or relative request path.
 * @param json Serialized JSON payload.
 * @param callbacks Optional success and error handlers.
 * @param options Headers, query parameters and overrides.
 * @return Dispatch completion future.
 * @throws Error If the shared HTTP callback budget is full.
 */
std::future<void> Client::PostJsonWithCallbacks(
    std::string_view url,
    std::string_view json,
    RequestCallbacks callbacks,
    RequestOptions   options) {
    SetJsonContentType(options);
    return PostWithCallbacks(url, json, std::move(callbacks), std::move(options));
}

/**
 * @brief Retrieve a resource and wait for its response.
 * @param url Absolute URL or request path accepted by this operation.
 * @param options Operation or session settings.
 * @return Complete HTTP response.
 */
Response Client::Get(std::string_view url, RequestOptions options) {
    return GetAsync(url, std::move(options)).get();
}

/**
 * @brief Retrieve a resource without blocking the caller.
 * @param url Absolute URL or request path accepted by this operation.
 * @param options Operation or session settings.
 * @return Future containing the response or request failure.
 */
std::future<Response> Client::GetAsync(std::string_view url, RequestOptions options) {
    return RequestAsync(Method::GET, url, {}, std::move(options));
}

/**
 * @brief Submit an HTTP POST with a raw body and wait for its response.
 * @param url Absolute URL or request path accepted by this operation.
 * @param body Raw request bytes.
 * @param options Operation or session settings.
 * @return Complete HTTP response.
 */
Response Client::Post(std::string_view url, std::string_view body, RequestOptions options) {
    return PostAsync(url, body, std::move(options)).get();
}

/**
 * @brief Submit a raw request body without waiting for a response.
 * @param url Absolute URL or request path accepted by this operation.
 * @param body Raw request bytes.
 * @param options Operation or session settings.
 * @return Future containing the response or request failure.
 */
std::future<Response>
Client::PostAsync(std::string_view url, std::string_view body, RequestOptions options) {
    return RequestAsync(Method::POST, url, body, std::move(options));
}

/**
 * @brief Send serialized JSON with an application/json content type by default.
 * @param url Absolute URL or request path accepted by this operation.
 * @param json Serialized JSON payload.
 * @param options Operation or session settings.
 * @return Complete HTTP response.
 */
Response Client::PostJson(std::string_view url, std::string_view json, RequestOptions options) {
    return PostJsonAsync(url, json, std::move(options)).get();
}

/**
 * @brief Submit serialized JSON without waiting for the response.
 * @param url Absolute URL or request path accepted by this operation.
 * @param json Serialized JSON payload.
 * @param options Operation or session settings.
 * @return Future containing the response or request failure.
 */
std::future<Response>
Client::PostJsonAsync(std::string_view url, std::string_view json, RequestOptions options) {
    SetJsonContentType(options);
    return PostAsync(url, json, std::move(options));
}

Response Client::Head(std::string_view url, RequestOptions options) {
    return HeadAsync(url, std::move(options)).get();
}

std::future<Response> Client::HeadAsync(std::string_view url, RequestOptions options) {
    return RequestAsync(Method::HEAD, url, {}, std::move(options));
}

Response Client::Put(std::string_view url, std::string_view body, RequestOptions options) {
    return PutAsync(url, body, std::move(options)).get();
}

std::future<Response> Client::PutAsync(std::string_view url, std::string_view body, RequestOptions options) {
    return RequestAsync(Method::PUT, url, body, std::move(options));
}

Response Client::Patch(std::string_view url, std::string_view body, RequestOptions options) {
    return PatchAsync(url, body, std::move(options)).get();
}

std::future<Response>
Client::PatchAsync(std::string_view url, std::string_view body, RequestOptions options) {
    return RequestAsync(Method::PATCH, url, body, std::move(options));
}

Response Client::Delete(std::string_view url, RequestOptions options) {
    return DeleteAsync(url, std::move(options)).get();
}

std::future<Response> Client::DeleteAsync(std::string_view url, RequestOptions options) {
    return RequestAsync(Method::Delete, url, {}, std::move(options));
}

Response Client::Options(std::string_view url, RequestOptions options) {
    return OptionsAsync(url, std::move(options)).get();
}

std::future<Response> Client::OptionsAsync(std::string_view url, RequestOptions options) {
    return RequestAsync(Method::OPTIONS, url, {}, std::move(options));
}

Response Client::RequestJson(
    Method method, std::string_view url, const XOS::Common::Value& value, RequestOptions options) {
    return RequestJsonAsync(method, url, value, std::move(options)).get();
}

std::future<Response> Client::RequestJsonAsync(
    Method method, std::string_view url, const XOS::Common::Value& value, RequestOptions options) {
    if (options.stop_token_.stop_requested()) {
        return RequestAsync(method, url, {}, std::move(options));
    }
    auto json = XOS::Common::WriteJson(value);
    if (!json) {
        std::promise<Response> rejected;
        auto future = rejected.get_future();
        rejected.set_exception(std::make_exception_ptr(
            Error(ErrorKind::INVALID_REQUEST, std::string(json.GetError()))));
        return future;
    }
    SetJsonContentType(options);
    return RequestAsync(method, url, json.GetValue(), std::move(options));
}

std::future<void> Client::RequestJsonWithCallbacks(
    Method method, std::string_view url, const XOS::Common::Value& value,
    RequestCallbacks callbacks, RequestOptions options) {
    if (options.stop_token_.stop_requested()) {
        return RequestWithCallbacks(method, url, std::move(callbacks), {}, std::move(options));
    }
    const auto json = XOS::Common::WriteJson(value);
    if (!json) {
        auto completion = std::make_shared<Detail::HttpCompletion>(std::move(callbacks));
        auto future = completion->GetFuture();
        completion->Fail(std::make_exception_ptr(
            Error(ErrorKind::INVALID_REQUEST, std::string(json.GetError()))));
        return future;
    }
    SetJsonContentType(options);
    return RequestWithCallbacks(method, url, std::move(callbacks), json.GetValue(), std::move(options));
}

Response Client::PutJson(std::string_view url, std::string_view json, RequestOptions options) {
    return PutJsonAsync(url, json, std::move(options)).get();
}

std::future<Response>
Client::PutJsonAsync(std::string_view url, std::string_view json, RequestOptions options) {
    SetJsonContentType(options);
    return PutAsync(url, json, std::move(options));
}

Response Client::PatchJson(std::string_view url, std::string_view json, RequestOptions options) {
    return PatchJsonAsync(url, json, std::move(options)).get();
}

std::future<Response>
Client::PatchJsonAsync(std::string_view url, std::string_view json, RequestOptions options) {
    SetJsonContentType(options);
    return PatchAsync(url, json, std::move(options));
}

}  // namespace Net
