/**
 * @file client.cc
 * @brief Transfers FTP, FTPS and SFTP files with libcurl.
 */

#include "client.h"
#include "core/completion.h"
#include "core/curl-transfer.h"
#include "core/io-payload.h"
#include "core/io-task.h"
#include "core/io-wait.h"

#if NXR_NET_HAS_FTP
#include "protocol/ftp/transport.h"
#endif
#if NXR_NET_HAS_SFTP
#include "protocol/sftp/transport.h"
#endif

#include <algorithm>
#include <cstring>

namespace Net {
namespace {

/**
 * @brief Received file bytes and failures recorded at the C callback boundary.
 */
struct DownloadBuffer {
    /**
     * @brief Response limit in bytes.
     */
    std::size_t limit_;

    /**
     * @brief Accumulated data and any callback failure.
     */
    std::string        data_;
    std::exception_ptr failure_;

    /**
     * @brief Capacity reserved while the response is buffered.
     */
    Detail::PayloadReservation reservation_{Detail::IoPayloadBudget()};
};

/**
 * @brief Open an easy handle with required FTP or SSH transport security.
 * @param options Transfer configuration.
 * @param url Absolute FTP, FTPS or SFTP URL.
 * @param stop Optional stop token borrowed during the transfer.
 * @param error libcurl error buffer.
 * @return Configured easy handle.
 */
Detail::EasyHandle FileHandle(
    const TransferOptions& options,
    const std::string&     url,
    const Net::StopToken& stop,
    char*                  error) {
    const auto marker = url.find("://");
    if (marker == std::string::npos || url.find('\0') != std::string::npos ||
        url.find('#') != std::string::npos) {
        throw std::invalid_argument("Invalid file transfer URL");
    }
    const auto scheme = std::string_view(url).substr(0, marker);
    if (scheme != "ftp" && scheme != "ftps" && scheme != "sftp") {
        throw std::invalid_argument("Expected an FTP, FTPS or SFTP URL");
    }
    const bool sftp = scheme == "sftp";
    if (!(sftp ? NXR_NET_HAS_SFTP : NXR_NET_HAS_FTP)) {
        throw Error(ErrorKind::INVALID_REQUEST, "This build does not include " + std::string(scheme));
    }
    Detail::RequireProtocol(scheme);
    const auto* protocol = scheme == "sftp" ? "sftp" : scheme == "ftps" ? "ftps" : "ftp";
    auto        handle   = Detail::ConfigureTransfer(options, url, protocol, stop, error);
    Detail::SetOption(handle.get(), CURLOPT_DISALLOW_USERNAME_IN_URL, 1L);
#if NXR_NET_HAS_SFTP
    if (sftp) {
        Detail::ConfigureSftp(handle.get(), options);
    }
#endif
#if NXR_NET_HAS_FTP
    if (!sftp) {
        Detail::ConfigureFtp(handle.get(), options);
    }
#endif
    return handle;
}

/**
 * @brief Receive file data within the configured budget.
 * @param data Input bytes borrowed during this call.
 * @param size Element size.
 * @param count Number of elements.
 * @param context Transfer-local download buffer.
 * @return Number of bytes accepted, or a write failure.
 */
std::size_t WriteFile(char* data, std::size_t size, std::size_t count, void* context) noexcept {
    auto&      buffer = *static_cast<DownloadBuffer*>(context);
    const auto bytes  = size * count;
    try {
        if (bytes > buffer.limit_ - buffer.data_.size()) {
            throw Error(
                ErrorKind::RESPONSE_TOO_LARGE, "File or directory listing exceeded the byte limit");
        }
        if (!buffer.reservation_.TryAdd(bytes)) {
            throw Error(ErrorKind::BACKPRESSURE, "File response payload budget reached");
        }
        buffer.data_.append(data, bytes);
        return bytes;
    } catch (...) {
        buffer.failure_ = std::current_exception();
        return CURL_WRITEFUNC_ERROR;
    }
}

/**
 * @brief Read the next part of a caller-supplied upload.
 * @param data Destination bytes.
 * @param size Element size.
 * @param count Number of available elements.
 * @param context View advanced past the supplied input.
 * @return Number of bytes copied.
 */
std::size_t ReadFile(char* data, std::size_t size, std::size_t count, void* context) noexcept {
    auto&      bytes  = *static_cast<std::string_view*>(context);
    const auto copied = std::min(bytes.size(), size * count);
    if (copied != 0) {
        std::memcpy(data, bytes.data(), copied);
        bytes.remove_prefix(copied);
    }
    return copied;
}

/**
 * @brief Retrieve file bytes or directory names.
 * @param options Transfer configuration.
 * @param url Absolute file or directory URL.
 * @param namesOnly Whether to request a names-only directory listing.
 * @param stop Optional cancellation token.
 * @return Owned response data.
 */
Detail::IoTask<std::string> Retrieve(
    std::shared_ptr<const TransferOptions> options,
    std::string                            url,
    bool                                   namesOnly,
    Net::StopToken                        stop) {
    if (namesOnly && !url.ends_with('/')) {
        throw std::invalid_argument("A directory listing URL must end in a slash");
    }
    char           error[CURL_ERROR_SIZE]{};
    DownloadBuffer buffer{options->max_bytes_, {}, {}};
    auto           handle = FileHandle(*options, url, stop, error);
    Detail::SetOption(handle.get(), CURLOPT_DIRLISTONLY, static_cast<long>(namesOnly));
    Detail::SetOption(handle.get(), CURLOPT_WRITEFUNCTION, &WriteFile);
    Detail::SetOption(handle.get(), CURLOPT_WRITEDATA, &buffer);
    const auto [result, events] = co_await Detail::AwaitCurl(handle.get());
    if (buffer.failure_) {
        std::rethrow_exception(buffer.failure_);
    }
    Detail::CheckTransferResult(result, error, stop);
    co_return std::move(buffer.data_);
}

/**
 * @brief Upload bytes through a suspended libcurl transfer.
 * @param options Shared transfer configuration.
 * @param url Absolute file URL.
 * @param data Borrowed or owned binary content.
 * @param stop Optional cancellation token.
 * @return Transfer awaiting upload completion.
 */
Detail::IoTask<void> SendFile(
    std::shared_ptr<const TransferOptions> options,
    std::string                            url,
    Detail::IoPayload                      data,
    Net::StopToken                        stop) {
    char error[CURL_ERROR_SIZE]{};
    auto bytes  = data.View();
    auto handle = FileHandle(*options, url, stop, error);
    Detail::SetOption(handle.get(), CURLOPT_UPLOAD, 1L);
    Detail::SetOption(
        handle.get(), CURLOPT_INFILESIZE_LARGE, static_cast<curl_off_t>(bytes.size()));
    Detail::SetOption(handle.get(), CURLOPT_READFUNCTION, &ReadFile);
    Detail::SetOption(handle.get(), CURLOPT_READDATA, &bytes);
    const auto [result, events] = co_await Detail::AwaitCurl(handle.get());
    Detail::CheckTransferResult(result, error, stop);
    co_return std::monostate{};
}

}  // namespace

/**
 * @brief Validate and retain file transfer options.
 * @param options File transfer configuration.
 */
FileTransferClient::FileTransferClient(TransferOptions options) {
    Detail::ValidateTransferOptions(options);
    options.ca_file_     = Detail::ResolveTrustFile(std::move(options.ca_file_));
    options.known_hosts_ = Detail::ResolveTrustFile(std::move(options.known_hosts_));
    options.private_key_ = Detail::ResolveTrustFile(std::move(options.private_key_));
    options_ = std::make_shared<const TransferOptions>(std::move(options));
}

/**
 * @brief Download a file into memory.
 * @param url Absolute file URL.
 * @param stop Optional cancellation token.
 * @return File bytes.
 */
std::string FileTransferClient::Download(std::string_view url, Net::StopToken stop) const {
    return DownloadAsync(url, stop).get();
}

/**
 * @brief Download a file on the shared I/O reactor.
 * @param url Absolute file URL copied into the operation.
 * @param stop Optional cancellation token.
 * @return Future for file bytes.
 */
std::future<std::string> FileTransferClient::DownloadAsync(
    std::string_view url,
    Net::StopToken  stop) const {
    return Detail::SubmitFuture<std::string>([&](auto completion) {
        StartDownload(url, stop, std::move(completion));
    });
}

/**
 * @brief Submit the operation and dispatch its result on the shared Net callback thread.
 * @param url Absolute file URL, copied before returning.
 * @param onComplete Owned callback for the completed outcome.
 * @param stop Optional cancellation token.
 * @return Future for callback dispatch.
 */
std::future<void> FileTransferClient::DownloadWithCallback(
    std::string_view url,
    AsyncCallback<std::string> onComplete,
    Net::StopToken stop) const {
    return Detail::SubmitCallback<std::string>(std::move(onComplete), [&](auto completion) {
        StartDownload(url, stop, std::move(completion));
    });
}

/**
 * @brief Submit with the selected completion.
 * @param url Absolute file URL, copied before returning.
 * @param stop Optional cancellation token.
 * @param completion Owned result endpoint.
 */
void FileTransferClient::StartDownload(
    std::string_view url,
    Net::StopToken stop,
    Detail::Completion<std::string> completion) const {
    Retrieve(options_, std::string(url), false, stop)
        .Start(std::move(completion), Detail::Deadline(options_->timeout_), stop);
}

/**
 * @brief Upload file bytes.
 * @param url Absolute file URL.
 * @param bytes Binary content borrowed for the operation.
 * @param stop Optional cancellation token.
 */
void FileTransferClient::Upload(std::string_view url, std::string_view bytes, Net::StopToken stop)
    const {
    if (bytes.size() > options_->max_bytes_) {
        throw std::invalid_argument("File upload exceeds the configured byte limit");
    }
    SendFile(options_, std::string(url), Detail::IoPayload(bytes), stop)
        .Start(Detail::Deadline(options_->timeout_), stop)
        .get();
}

/**
 * @brief Upload file bytes on the shared I/O reactor.
 * @param url Absolute file URL copied into the operation.
 * @param bytes Binary content copied before returning.
 * @param stop Optional cancellation token.
 * @return Future for upload completion.
 */
std::future<void> FileTransferClient::UploadAsync(
    std::string_view url,
    std::string_view bytes,
    Net::StopToken  stop) const {
    return Detail::SubmitFuture<void>([&](auto completion) {
        StartUpload(url, bytes, stop, std::move(completion));
    });
}

/**
 * @brief Submit the operation and dispatch its result on the shared Net callback thread.
 * @param url Absolute file URL, copied before returning.
 * @param bytes Binary file contents copied before returning.
 * @param onComplete Owned callback for the completed outcome.
 * @param stop Optional cancellation token.
 * @return Future for callback dispatch.
 */
std::future<void> FileTransferClient::UploadWithCallback(
    std::string_view url,
    std::string_view bytes,
    AsyncCallback<void> onComplete,
    Net::StopToken stop) const {
    return Detail::SubmitCallback<void>(std::move(onComplete), [&](auto completion) {
        StartUpload(url, bytes, stop, std::move(completion));
    });
}

/**
 * @brief Submit with the selected completion.
 * @param url Absolute file URL, copied before returning.
 * @param bytes Binary file contents copied before returning.
 * @param stop Optional cancellation token.
 * @param completion Owned result endpoint.
 */
void FileTransferClient::StartUpload(
    std::string_view url,
    std::string_view bytes,
    Net::StopToken stop,
    Detail::Completion<void> completion) const {
    if (bytes.size() > options_->max_bytes_) {
        throw std::invalid_argument("File upload exceeds the configured byte limit");
    }
    SendFile(options_, std::string(url), Detail::IoPayload::Copy(bytes), stop)
        .Start(std::move(completion), Detail::Deadline(options_->timeout_), stop);
}

/**
 * @brief List a directory's entry names.
 * @param url Absolute directory URL with a trailing slash.
 * @param stop Optional cancellation token.
 * @return Server-provided directory name listing.
 */
std::string FileTransferClient::List(std::string_view url, Net::StopToken stop) const {
    return ListAsync(url, stop).get();
}

/**
 * @brief List a directory on the shared I/O reactor.
 * @param url Absolute directory URL copied into the operation.
 * @param stop Optional cancellation token.
 * @return Future for the directory name listing.
 */
std::future<std::string> FileTransferClient::ListAsync(std::string_view url, Net::StopToken stop)
    const {
    return Detail::SubmitFuture<std::string>([&](auto completion) {
        StartList(url, stop, std::move(completion));
    });
}

/**
 * @brief Submit the operation and dispatch its result on the shared Net callback thread.
 * @param url Absolute directory URL copied before returning.
 * @param onComplete Owned callback for the completed outcome.
 * @param stop Optional cancellation token.
 * @return Future for callback dispatch.
 */
std::future<void> FileTransferClient::ListWithCallback(
    std::string_view url,
    AsyncCallback<std::string> onComplete,
    Net::StopToken stop) const {
    return Detail::SubmitCallback<std::string>(std::move(onComplete), [&](auto completion) {
        StartList(url, stop, std::move(completion));
    });
}

/**
 * @brief Submit with the selected completion.
 * @param url Absolute directory URL copied before returning.
 * @param stop Optional cancellation token.
 * @param completion Owned result endpoint.
 */
void FileTransferClient::StartList(
    std::string_view url,
    Net::StopToken stop,
    Detail::Completion<std::string> completion) const {
    Retrieve(options_, std::string(url), true, stop)
        .Start(std::move(completion), Detail::Deadline(options_->timeout_), stop);
}

}  // namespace Net
