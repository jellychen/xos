/**
 * @file client.cc
 * @brief Connects the public HTTP operations to their per-client state.
 */

#include "client.h"
#include "client-impl.h"
#include <utility>

namespace Net {

/**
 * @brief Create a session with independent cookies and shared transport scheduling.
 * @param options HTTP defaults, connection limits and optional cookie storage.
 * @throws std::invalid_argument If the base URL, timeout or concurrency limit is invalid.
 * @throws Error If libcurl or cookie storage cannot be initialized.
 */
Client::Client(ClientOptions options) : Client(std::move(options), false) {}

Client::Client(ClientOptions options, bool downloadWorker)
    : impl_(std::make_shared<Impl>(std::move(options), downloadWorker)) {}

/**
 * @brief Wait for network work submitted by this client before releasing its session.
 */
Client::~Client() {
    impl_->Drain();
}

/**
 * @brief Submit an HTTP request. The future exposes the response or any error.
 * @param method HTTP request method.
 * @param url Absolute URL or request path accepted by this operation.
 * @param body Raw request bytes.
 * @param options Operation or session settings.
 * @return Future containing the response or request failure.
 * @throws std::invalid_argument If the total request timeout is outside the supported range.
 */
std::future<Response> Client::RequestAsync(
    Method           method,
    std::string_view url,
    std::string_view body,
    RequestOptions   options) {
    return impl_->RequestAsync(method, url, body, std::move(options));
}

void Client::HeadWithHandler(std::string_view url, RequestOptions options,
                             std::function<void(Response, std::exception_ptr)> handler) {
    impl_->RequestWithHandler(Method::HEAD, url, {}, std::move(options), std::move(handler));
}

/**
 * @brief Submit a request and dispatch its result on the shared callback pool.
 * @param method HTTP method.
 * @param url Absolute HTTP(S) URL or a path relative to the base URL.
 * @param callbacks Optional success and error handlers.
 * @param body Raw request bytes copied for the asynchronous transfer.
 * @param options Headers, query parameters and overrides.
 * @return Future that reports completion, request failures and callback exceptions.
 * @throws Error If the shared HTTP callback budget is full.
 */
std::future<void> Client::RequestWithCallbacks(
    Method           method,
    std::string_view url,
    RequestCallbacks callbacks,
    std::string_view body,
    RequestOptions   options) {
    return impl_->RequestWithCallbacks(method, url, body, std::move(options), std::move(callbacks));
}

/**
 * @brief Clear the in-memory cookies and remove the cookie file.
 * @throws Error If the cookie engine or persistent store cannot be cleared.
 */
void Client::ClearCookies() {
    ClearCookiesAsync().get();
}

void Client::ClearCookies(std::chrono::milliseconds timeout) {
    ClearCookiesAsync(timeout).get();
}

/**
 * @brief Clear cookies after earlier requests finish and before later requests start.
 * @return Future resolved after the cookie clear succeeds or fails.
 */
std::future<void> Client::ClearCookiesAsync() {
    return impl_->ClearCookiesAsync();
}

std::future<void> Client::ClearCookiesAsync(std::chrono::milliseconds timeout) {
    return impl_->ClearCookiesAsync(timeout);
}

/**
 * @brief Dispatch the response or the original request exception.
 */
std::future<void> Client::RequestWithCallback(
    Method method, std::string_view url, AsyncCallback<Response> callback,
    std::string_view body, RequestOptions options) {
    return Detail::SubmitCallback<Response>(std::move(callback), [&](auto completion) {
        auto target = std::make_shared<Detail::Completion<Response>>(std::move(completion));
        impl_->RequestWithHandler(
            method, url, body, std::move(options),
            [target](Response response, std::exception_ptr failure) {
                if (failure) {
                    target->set_exception(std::move(failure));
                } else {
                    target->set_value(std::move(response));
                }
            });
    });
}

/**
 * @brief Dispatch the outcome of an ordered cookie clear.
 */
std::future<void> Client::ClearCookiesWithCallback(
    AsyncCallback<void> callback, std::optional<std::chrono::milliseconds> timeout) {
    return Detail::SubmitCallback<void>(std::move(callback), [&](auto completion) {
        impl_->StartCookieClear(timeout, std::move(completion));
    });
}

}  // namespace Net
