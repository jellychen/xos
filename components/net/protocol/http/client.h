/**
 * @file client.h
 * @brief HTTP client with asynchronous requests and an optional persistent cookie jar.
 */

#ifndef NXR_NET_PROTOCOL_HTTP_CLIENT_H
#define NXR_NET_PROTOCOL_HTTP_CLIENT_H

#include "client-options.h"
#include "core/async-callback.h"
#include "core/error.h"
#include "method.h"
#include "request-callbacks.h"
#include "request-options.h"
#include "response.h"

#ifndef NXR_NET_NATIVE_DOWNLOADS
#include "core/url.h"
#endif

#include <chrono>
#include <concepts>
#include <functional>
#include <future>
#include <memory>
#include <string_view>
#include <type_traits>
#include <utility>

namespace Net {
namespace Detail {
class HttpReactor;
}

/**
 * @brief An independent HTTP session. Reuse the client to share connections and cookies.
 *
 * Requests and cookie clears can be submitted by multiple threads. Destruction waits for
 * submitted work to finish. Keep a single active client per persistent cookie file.
 */
class Client final {
public:

    /**
     * @brief Create a session with independent cookies and shared transport scheduling.
     * @param options Operation or session settings.
     */
    explicit Client(ClientOptions options = {});

    /**
     * @brief Wait for network work submitted by this client before releasing its session.
     */
    ~Client();

    /**
     * @brief Disallows duplicating ownership of the HTTP session and its async work.
     */
    Client(const Client&) = delete;

    /**
     * @brief Disallows replacing the HTTP session and its async work by copy.
     */
    Client& operator=(const Client&) = delete;

    /**
     * @brief Execute an HTTP request and wait for the response.
     * @param method HTTP method.
     * @param url Absolute HTTP(S) URL or a path relative to the client's base URL.
     * @param body Raw request bytes. GET and HEAD require an empty body.
     * @param options Request headers, query parameters and overrides.
     * @return The completed response.
     */
    [[nodiscard]] Response Request(
        Method           method,
        std::string_view url,
        std::string_view body    = {},
        RequestOptions   options = {});

    /**
     * @brief Submit an HTTP request. The future exposes the response or any error.
     * @param method HTTP request method.
     * @param url Absolute URL or request path accepted by this operation.
     * @param body Raw request bytes.
     * @param options Operation or session settings.
     * @return Future containing the response or request failure.
     */
    [[nodiscard]] std::future<Response> RequestAsync(
        Method           method,
        std::string_view url,
        std::string_view body    = {},
        RequestOptions   options = {});

    /**
     * @brief Send any HTTP method and deliver the owned response or error on the Net dispatcher.
     * @param method HTTP verb.
     * @param url Absolute URL or path relative to the client base URL.
     * @param callback Owned response or error handler.
     * @param body Optional request body copied before return.
     * @param options Per-request overrides including timeout and cancellation.
     * @return Future for callback completion.
     */
    std::future<void> RequestWithCallback(
        Method method, std::string_view url, AsyncCallback<Response> callback,
        std::string_view body = {}, RequestOptions options = {});

    /**
     * @brief Send a GET and dispatch its response or error.
     * @param url Absolute URL or path relative to the client base URL.
     * @param callback Owned response or error handler.
     * @param options Per-request overrides.
     * @return Future for callback completion.
     */
    std::future<void> GetWithCallback(
        std::string_view url, AsyncCallback<Response> callback, RequestOptions options = {}) {
        return RequestWithCallback(Method::GET, url, std::move(callback), {}, std::move(options));
    }

    /**
     * @brief Submit a request and dispatch its result on the shared callback pool.
     * @param method HTTP method.
     * @param url Absolute HTTP(S) URL or a path relative to the base URL.
     * @param callbacks Optional success and error handlers.
     * @param body Raw request bytes copied for the asynchronous transfer.
     * @param options Headers, query parameters and overrides.
     * @return Future completed after dispatch. Request and callback exceptions propagate through
     * it.
     * @throws Error If the shared HTTP callback budget is full.
     */
    [[nodiscard]] std::future<void> RequestWithCallbacks(
        Method           method,
        std::string_view url,
        RequestCallbacks callbacks,
        std::string_view body    = {},
        RequestOptions   options = {});

    /**
     * @brief Submit an HTTP GET and dispatch its result.
     * @param url Absolute URL or relative request path.
     * @param callbacks Optional success and error handlers.
     * @param options Headers, query parameters and overrides.
     * @return Dispatch completion future.
     * @throws Error If the shared HTTP callback budget is full.
     */
    [[nodiscard]] std::future<void>
    GetWithCallbacks(std::string_view url, RequestCallbacks callbacks, RequestOptions options = {});

    /**
     * @brief Submit an HTTP POST with a raw body and dispatch its result.
     * @param url Absolute URL or relative request path.
     * @param body Raw request bytes.
     * @param callbacks Optional success and error handlers.
     * @param options Headers, query parameters and overrides.
     * @return Dispatch completion future.
     * @throws Error If the shared HTTP callback budget is full.
     */
    [[nodiscard]] std::future<void> PostWithCallbacks(
        std::string_view url,
        std::string_view body,
        RequestCallbacks callbacks,
        RequestOptions   options = {});

    /**
     * @brief Submit a JSON POST and dispatch its result.
     * @param url Absolute URL or relative request path.
     * @param json Serialized JSON payload.
     * @param callbacks Optional success and error handlers.
     * @param options Headers, query parameters and overrides.
     * @return Dispatch completion future.
     * @throws Error If the shared HTTP callback budget is full.
     */
    [[nodiscard]] std::future<void> PostJsonWithCallbacks(
        std::string_view url,
        std::string_view json,
        RequestCallbacks callbacks,
        RequestOptions   options = {});

    /**
     * @brief Retrieve a resource and wait for its response.
     * @param url Absolute URL or request path accepted by this operation.
     * @param options Operation or session settings.
     * @return Complete HTTP response.
     */
    [[nodiscard]] Response Get(std::string_view url, RequestOptions options = {});

    /**
     * @brief Retrieve a resource without blocking the caller.
     * @param url Absolute URL or request path accepted by this operation.
     * @param options Operation or session settings.
     * @return Future containing the response or request failure.
     */
    [[nodiscard]] std::future<Response> GetAsync(std::string_view url, RequestOptions options = {});

    /**
     * @brief Queue work for application callback dispatch.
     * @param url Absolute URL or request path accepted by this operation.
     * @param body Raw request bytes.
     * @param options Operation or session settings.
     * @return Complete HTTP response.
     */
    [[nodiscard]] Response
    Post(std::string_view url, std::string_view body, RequestOptions options = {});

    /**
     * @brief Submit a raw request body without waiting for a response.
     * @param url Absolute URL or request path accepted by this operation.
     * @param body Raw request bytes.
     * @param options Operation or session settings.
     * @return Future containing the response or request failure.
     */
    [[nodiscard]] std::future<Response>
    PostAsync(std::string_view url, std::string_view body, RequestOptions options = {});

    /**
     * @brief Send serialized JSON with an application/json content type by default.
     * @param url Absolute URL or request path accepted by this operation.
     * @param json Serialized JSON payload.
     * @param options Operation or session settings.
     * @return Complete HTTP response.
     */
    [[nodiscard]] Response
    PostJson(std::string_view url, std::string_view json, RequestOptions options = {});

    /**
     * @brief Submit serialized JSON without waiting for the response.
     * @param url Absolute URL or request path accepted by this operation.
     * @param json Serialized JSON payload.
     * @param options Operation or session settings.
     * @return Future containing the response or request failure.
     */
    [[nodiscard]] std::future<Response>
    PostJsonAsync(std::string_view url, std::string_view json, RequestOptions options = {});

    /** @brief Retrieve response metadata without reading a body. */
    [[nodiscard]] Response Head(std::string_view url, RequestOptions options = {});
    [[nodiscard]] std::future<Response> HeadAsync(std::string_view url, RequestOptions options = {});

    /** @brief Replace a representation with the supplied bytes. */
    [[nodiscard]] Response Put(std::string_view url, std::string_view body, RequestOptions options = {});
    [[nodiscard]] std::future<Response>
    PutAsync(std::string_view url, std::string_view body, RequestOptions options = {});

    /** @brief Apply a partial update with the supplied bytes. */
    [[nodiscard]] Response Patch(std::string_view url, std::string_view body, RequestOptions options = {});
    [[nodiscard]] std::future<Response>
    PatchAsync(std::string_view url, std::string_view body, RequestOptions options = {});

    /** @brief Delete a resource. Use Request if the endpoint takes a DELETE body. */
    [[nodiscard]] Response Delete(std::string_view url, RequestOptions options = {});
    [[nodiscard]] std::future<Response> DeleteAsync(std::string_view url, RequestOptions options = {});

    /** @brief Query the communication options for a resource. */
    [[nodiscard]] Response Options(std::string_view url, RequestOptions options = {});
    [[nodiscard]] std::future<Response> OptionsAsync(std::string_view url, RequestOptions options = {});

    /** @brief Send an owned JSON value with the selected HTTP verb. */
    [[nodiscard]] Response RequestJson(
        Method method, std::string_view url, const XOS::Common::Value& value, RequestOptions options = {});
    [[nodiscard]] std::future<Response> RequestJsonAsync(
        Method method, std::string_view url, const XOS::Common::Value& value, RequestOptions options = {});

    /** @brief Submit an owned JSON value and dispatch success or failure on the callback pool. */
    [[nodiscard]] std::future<void> RequestJsonWithCallbacks(
        Method method, std::string_view url, const XOS::Common::Value& value,
        RequestCallbacks callbacks, RequestOptions options = {});

    /** @brief Serialize an owned JSON value at submission. String inputs use the raw overload. */
    template <class Value> requires std::same_as<std::remove_cvref_t<Value>, XOS::Common::Value>
    [[nodiscard]] Response PostJson(std::string_view url, Value&& value, RequestOptions options = {}) {
        return RequestJson(Method::POST, url, value, std::move(options));
    }

    template <class Value> requires std::same_as<std::remove_cvref_t<Value>, XOS::Common::Value>
    [[nodiscard]] std::future<Response>
    PostJsonAsync(std::string_view url, Value&& value, RequestOptions options = {}) {
        return RequestJsonAsync(Method::POST, url, value, std::move(options));
    }

    template <class Value> requires std::same_as<std::remove_cvref_t<Value>, XOS::Common::Value>
    [[nodiscard]] std::future<void> PostJsonWithCallbacks(
        std::string_view url, Value&& value, RequestCallbacks callbacks, RequestOptions options = {}) {
        return RequestJsonWithCallbacks(Method::POST, url, value, std::move(callbacks), std::move(options));
    }

    /** @brief Replace or update a representation with serialized JSON. */
    [[nodiscard]] Response PutJson(std::string_view url, std::string_view json, RequestOptions options = {});
    [[nodiscard]] std::future<Response>
    PutJsonAsync(std::string_view url, std::string_view json, RequestOptions options = {});
    [[nodiscard]] Response PatchJson(std::string_view url, std::string_view json, RequestOptions options = {});
    [[nodiscard]] std::future<Response>
    PatchJsonAsync(std::string_view url, std::string_view json, RequestOptions options = {});

    template <class Value> requires std::same_as<std::remove_cvref_t<Value>, XOS::Common::Value>
    [[nodiscard]] Response PutJson(std::string_view url, Value&& value, RequestOptions options = {}) {
        return RequestJson(Method::PUT, url, value, std::move(options));
    }

    template <class Value> requires std::same_as<std::remove_cvref_t<Value>, XOS::Common::Value>
    [[nodiscard]] std::future<Response>
    PutJsonAsync(std::string_view url, Value&& value, RequestOptions options = {}) {
        return RequestJsonAsync(Method::PUT, url, value, std::move(options));
    }

    template <class Value> requires std::same_as<std::remove_cvref_t<Value>, XOS::Common::Value>
    [[nodiscard]] Response PatchJson(std::string_view url, Value&& value, RequestOptions options = {}) {
        return RequestJson(Method::PATCH, url, value, std::move(options));
    }

    template <class Value> requires std::same_as<std::remove_cvref_t<Value>, XOS::Common::Value>
    [[nodiscard]] std::future<Response>
    PatchJsonAsync(std::string_view url, Value&& value, RequestOptions options = {}) {
        return RequestJsonAsync(Method::PATCH, url, value, std::move(options));
    }

#ifndef NXR_NET_NATIVE_DOWNLOADS
    /**
     * @brief Clear the in-memory cookies and remove the cookie file.
     */
    void ClearCookies();

    /** @brief Clear cookies if the operation reaches the front of the queue within timeout. */
    void ClearCookies(std::chrono::milliseconds timeout);

    /**
     * @brief Clear cookies after earlier requests finish and before later requests start.
     * @return Future resolved after the cookie clear succeeds or fails.
     */
    [[nodiscard]] std::future<void> ClearCookiesAsync();

    /** @brief Queue a cookie clear with a deadline to begin the operation. */
    [[nodiscard]] std::future<void> ClearCookiesAsync(std::chrono::milliseconds timeout);

    /**
     * @brief Queue a cookie clear and dispatch the result when the barrier completes.
     * @param callback Owned completion handler.
     * @param timeout Optional deadline to begin clearing.
     * @return Future for callback completion.
     */
    std::future<void> ClearCookiesWithCallback(
        AsyncCallback<void> callback, std::optional<std::chrono::milliseconds> timeout = {});
#endif

private:

    friend class Detail::HttpReactor;
    friend class DnsClient;
    friend class HttpDownloader;
    friend class PingClient;
    class Impl;

    Client(ClientOptions options, bool downloadWorker);

    /** @brief Deliver an internal HEAD result without occupying application callback workers. */
    void HeadWithHandler(std::string_view url, RequestOptions options,
                         std::function<void(Response, std::exception_ptr)> handler);

    /**
     * @brief Shared session state kept alive by in-flight transfers.
     */
    std::shared_ptr<Impl> impl_;
};

}  // namespace Net

#endif  // NXR_NET_PROTOCOL_HTTP_CLIENT_H
