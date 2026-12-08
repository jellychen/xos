#ifndef NXR_NET_PROTOCOL_HTTP_DOWNLOADER_H
#define NXR_NET_PROTOCOL_HTTP_DOWNLOADER_H

#include "client-options.h"
#include "core/async-callback.h"
#include "core/error.h"
#include "request-options.h"
#include "response.h"

#include <filesystem>
#include <future>
#include <memory>
#include <string_view>
#include <utility>

namespace Net {

/** @brief Blocking and asynchronous GET downloads over HTTP and HTTPS. */
class HttpDownloader final {
public:
    explicit HttpDownloader(ClientOptions options = {});
    ~HttpDownloader();

    HttpDownloader(const HttpDownloader&) = delete;
    HttpDownloader& operator=(const HttpDownloader&) = delete;

    /** @brief Download into memory and wait within the request's total timeout. */
    [[nodiscard]] Response DownloadToMemory(std::string_view url, RequestOptions options = {}) {
        return DownloadToMemoryAsync(url, std::move(options)).get();
    }

    /** @brief Stream to a file and wait within the request's total timeout. */
    void DownloadToFile(
        std::string_view url, const std::filesystem::path& destination, RequestOptions options = {}) {
        DownloadToFileAsync(url, destination, std::move(options)).get();
    }

    /**
     * @brief Download binary bytes into Response::body_.
     * @details The future carries HTTP, transport and cancellation errors. Supply an absolute
     * URL or configure ClientOptions::base_url_ to use relative paths.
     */
    [[nodiscard]] std::future<Response>
    DownloadToMemoryAsync(std::string_view url, RequestOptions options = {});

    /**
     * @brief Stream bytes to a private file and atomically replace the destination on success.
     * @details The caller supplies a destination in an existing, trusted directory. Failures and
     * cancellation before publication leave the existing file intact. HTTP 206 is rejected.
     * The response body limit applies to decoded bytes. Relative destinations resolve at submission.
     */
    [[nodiscard]] std::future<void> DownloadToFileAsync(
        std::string_view url, const std::filesystem::path& destination, RequestOptions options = {});

    /**
     * @brief Download to memory and dispatch the complete HTTP response or error.
     * @param url Absolute URL or relative path.
     * @param callback Owned completion handler.
     * @param options Per-request overrides including timeout and cancellation.
     * @return Future for callback completion.
     */
    std::future<void> DownloadToMemoryWithCallback(
        std::string_view url, AsyncCallback<Response> callback, RequestOptions options = {});

    /**
     * @brief Download to a file and dispatch completion after publishing it or cleaning up.
     * @param url Absolute URL or relative path.
     * @param destination Target file path resolved at submission.
     * @param callback Owned completion handler.
     * @param options Per-request overrides including timeout and cancellation.
     * @return Future for callback completion.
     */
    std::future<void> DownloadToFileWithCallback(
        std::string_view url, const std::filesystem::path& destination,
        AsyncCallback<void> callback, RequestOptions options = {});

private:
    class Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace Net

#endif  // NXR_NET_PROTOCOL_HTTP_DOWNLOADER_H
