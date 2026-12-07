#ifndef NXR_NET_PROTOCOL_HTTP_DOWNLOADER_H
#define NXR_NET_PROTOCOL_HTTP_DOWNLOADER_H

#include "client-options.h"
#include "../../core/error.h"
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

private:
    class Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace Net

#endif  // NXR_NET_PROTOCOL_HTTP_DOWNLOADER_H
