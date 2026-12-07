#include "http-downloader.h"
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

}  // namespace Net
