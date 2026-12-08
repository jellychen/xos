/**
 * @file client.h
 * @brief Synchronous and asynchronous FTP, FTPS and SFTP file operations.
 */

#ifndef NXR_NET_PROTOCOL_FILE_TRANSFER_CLIENT_H
#define NXR_NET_PROTOCOL_FILE_TRANSFER_CLIENT_H

#include "core/async-callback.h"
#include "core/stop-token.h"
#include "core/transfer-options.h"

#include <future>
#include <memory>
#include <string_view>

namespace Net {

/**
 * @brief Executes file and directory operations against explicit FTP or SFTP URLs.
 */
class FileTransferClient final {
public:

    /**
     * @brief Retain file transfer credentials and limits.
     * @param options File transfer options and optional SFTP known-hosts and key paths.
     */
    explicit FileTransferClient(TransferOptions options = {});

    /**
     * @brief Download a file into an owned binary string.
     * @param url Absolute FTP, FTPS or SFTP file URL with an encoded path.
     * @param stop Optional cancellation token.
     * @return File bytes.
     */
    [[nodiscard]] std::string Download(std::string_view url, Net::StopToken stop = {}) const;

    /**
     * @brief Download a file asynchronously.
     * @param url Absolute file URL, copied before returning.
     * @param stop Optional cancellation token.
     * @return Future for the file bytes.
     */
    [[nodiscard]] std::future<std::string> DownloadAsync(
        std::string_view url,
        Net::StopToken  stop = {}) const;

    /**
     * @brief Start the operation and report its outcome on the shared Net callback thread.
     * @param url Absolute file URL, copied before returning.
     * @param onComplete Owned callback for the completed outcome.
     * @param stop Optional cancellation token.
     * @return Future settled after the callback returns, carrying any operation or callback failure.
     */
    std::future<void> DownloadWithCallback(
        std::string_view url,
        AsyncCallback<std::string> onComplete,
        Net::StopToken stop = {}) const;

    /**
     * @brief Upload raw bytes to the given file.
     * @param url Absolute FTP, FTPS or SFTP file URL.
     * @param bytes Binary file contents borrowed until return.
     * @param stop Optional cancellation token.
     */
    void Upload(std::string_view url, std::string_view bytes, Net::StopToken stop = {}) const;

    /**
     * @brief Upload raw bytes asynchronously.
     * @param url Absolute file URL, copied before returning.
     * @param bytes Binary file contents copied before returning.
     * @param stop Optional cancellation token.
     * @return Future for upload completion.
     */
    [[nodiscard]] std::future<void>
    UploadAsync(std::string_view url, std::string_view bytes, Net::StopToken stop = {}) const;

    /**
     * @brief Start the operation and report its outcome on the shared Net callback thread.
     * @param url Absolute file URL, copied before returning.
     * @param bytes Binary file contents copied before returning.
     * @param onComplete Owned callback for the completed outcome.
     * @param stop Optional cancellation token.
     * @return Future settled after the callback returns, carrying any operation or callback failure.
     */
    std::future<void> UploadWithCallback(
        std::string_view url,
        std::string_view bytes,
        AsyncCallback<void> onComplete,
        Net::StopToken stop = {}) const;

    /**
     * @brief List directory entry names.
     * @param url Absolute directory URL ending in a slash.
     * @param stop Optional cancellation token.
     * @return Raw name listing supplied by libcurl.
     */
    [[nodiscard]] std::string List(std::string_view url, Net::StopToken stop = {}) const;

    /**
     * @brief List directory entry names asynchronously.
     * @param url Absolute directory URL copied before returning.
     * @param stop Optional cancellation token.
     * @return Future for the raw name listing.
     */
    [[nodiscard]] std::future<std::string> ListAsync(
        std::string_view url,
        Net::StopToken  stop = {}) const;

    /**
     * @brief Start the operation and report its outcome on the shared Net callback thread.
     * @param url Absolute directory URL copied before returning.
     * @param onComplete Owned callback for the completed outcome.
     * @param stop Optional cancellation token.
     * @return Future settled after the callback returns, carrying any operation or callback failure.
     */
    std::future<void> ListWithCallback(
        std::string_view url,
        AsyncCallback<std::string> onComplete,
        Net::StopToken stop = {}) const;

private:

    /**
     * @brief Submit with the selected completion.
     * @param url Absolute file URL, copied before returning.
     * @param stop Optional cancellation token.
     * @param completion Owned result endpoint.
     */
    void StartDownload(
        std::string_view url,
        Net::StopToken stop,
        Detail::Completion<std::string> completion) const;

    /**
     * @brief Submit with the selected completion.
     * @param url Absolute file URL, copied before returning.
     * @param bytes Binary file contents copied before returning.
     * @param stop Optional cancellation token.
     * @param completion Owned result endpoint.
     */
    void StartUpload(
        std::string_view url,
        std::string_view bytes,
        Net::StopToken stop,
        Detail::Completion<void> completion) const;

    /**
     * @brief Submit with the selected completion.
     * @param url Absolute directory URL copied before returning.
     * @param stop Optional cancellation token.
     * @param completion Owned result endpoint.
     */
    void StartList(
        std::string_view url,
        Net::StopToken stop,
        Detail::Completion<std::string> completion) const;


    /**
     * @brief Owns immutable transfer options across pending operations.
     */
    std::shared_ptr<const TransferOptions> options_;
};

}  // namespace Net

#endif  // NXR_NET_PROTOCOL_FILE_TRANSFER_CLIENT_H
