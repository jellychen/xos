#include "downloader.h"
#include "client-impl.h"

namespace Net {

class HttpDownloader::Impl final {
public:
    explicit Impl(ClientOptions options) : client(std::move(options), true) {}

    Client client;
};

HttpDownloader::HttpDownloader(ClientOptions options)
    : impl_(std::make_unique<Impl>(std::move(options))) {}

HttpDownloader::~HttpDownloader() = default;

std::future<Response> HttpDownloader::DownloadToMemoryAsync(
    std::string_view url, RequestOptions options) {
    options.throw_on_http_error_ = true;
    return impl_->client.GetAsync(url, std::move(options));
}

std::future<void> HttpDownloader::DownloadToFileAsync(
    std::string_view url, const std::filesystem::path& destination, RequestOptions options) {
    return impl_->client.impl_->DownloadToFileAsync(url, destination, std::move(options));
}

/**
 * @brief Dispatch an owned in-memory download or its original error.
 */
std::future<void> HttpDownloader::DownloadToMemoryWithCallback(
    std::string_view url, AsyncCallback<Response> callback, RequestOptions options) {
    options.throw_on_http_error_ = true;
    return impl_->client.GetWithCallback(url, std::move(callback), std::move(options));
}

/**
 * @brief Dispatch completion once an atomic file download is settled.
 */
std::future<void> HttpDownloader::DownloadToFileWithCallback(
    std::string_view url, const std::filesystem::path& destination,
    AsyncCallback<void> callback, RequestOptions options) {
    return Detail::SubmitCallback<void>(std::move(callback), [&](auto completion) {
        impl_->client.impl_->StartFileDownload(
            url, destination, std::move(options), std::move(completion));
    });
}

}  // namespace Net
