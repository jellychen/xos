/**
 * @file client.h
 * @brief Synchronous and asynchronous SMB2/3 file operations.
 */

#ifndef NXR_NET_PROTOCOL_SMB_CLIENT_H
#define NXR_NET_PROTOCOL_SMB_CLIENT_H

#include "core/async-callback.h"
#include "core/stop-token.h"
#include "core/transfer-options.h"

#include <future>
#include <memory>
#include <string_view>
#include <vector>

namespace Net {

/**
 * @brief Reads, writes and lists files in an authenticated SMB2/3 share.
 */
class SmbClient final {
public:

    /**
     * @brief Configure an SMB2/3 share and require signing for each connection.
     * @param address Numeric IPv4 or IPv6 address.
     * @param share Share name advertised by the server.
     * @param options Credentials and transfer limits. require_tls_ requests SMB3 encryption.
     * @param port TCP port of the SMB service.
     */
    SmbClient(
        std::string_view address,
        std::string_view share,
        TransferOptions  options,
        std::uint16_t    port = 445);

    /**
     * @brief Download a file from the configured share.
     * @param path File path relative to the share.
     * @param stop Optional cancellation token.
     * @return File contents.
     */
    [[nodiscard]] std::string Download(std::string_view path, Net::StopToken stop = {}) const;

    /**
     * @brief Download a file asynchronously.
     * @param path Relative path copied before returning.
     * @param stop Optional cancellation token.
     * @return Future for file contents.
     */
    [[nodiscard]] std::future<std::string> DownloadAsync(
        std::string_view path,
        Net::StopToken  stop = {}) const;

    /**
     * @brief Start the operation and report its outcome on the shared Net callback thread.
     * @param path Relative path copied before returning.
     * @param onComplete Owned callback for the completed outcome.
     * @param stop Optional cancellation token.
     * @return Future settled after the callback returns, carrying any operation or callback failure.
     */
    std::future<void> DownloadWithCallback(
        std::string_view path,
        AsyncCallback<std::string> onComplete,
        Net::StopToken stop = {}) const;

    /**
     * @brief Write bytes to a file, replacing an existing file at the given path.
     * @param path File path relative to the share.
     * @param bytes Exact file contents borrowed until the call returns.
     * @param stop Optional cancellation token.
     */
    void Upload(std::string_view path, std::string_view bytes, Net::StopToken stop = {}) const;

    /**
     * @brief Write bytes to a file asynchronously.
     * @param path Relative path copied before returning.
     * @param bytes File content copied before returning.
     * @param stop Optional cancellation token.
     * @return Future for the completed file transfer.
     */
    [[nodiscard]] std::future<void>
    UploadAsync(std::string_view path, std::string_view bytes, Net::StopToken stop = {}) const;

    /**
     * @brief Start the operation and report its outcome on the shared Net callback thread.
     * @param path Relative path copied before returning.
     * @param bytes File content copied before returning.
     * @param onComplete Owned callback for the completed outcome.
     * @param stop Optional cancellation token.
     * @return Future settled after the callback returns, carrying any operation or callback failure.
     */
    std::future<void> UploadWithCallback(
        std::string_view path,
        std::string_view bytes,
        AsyncCallback<void> onComplete,
        Net::StopToken stop = {}) const;

    /**
     * @brief List entry names, checking the configured byte limit on each page.
     * @param path Directory path relative to the share, or empty for the share root.
     * @param stop Optional cancellation token.
     * @return Entry names.
     */
    [[nodiscard]] std::vector<std::string> List(
        std::string_view path = {},
        Net::StopToken  stop = {}) const;

    /**
     * @brief List entry names asynchronously, checking the byte limit on each page.
     * @param path Directory path copied before returning.
     * @param stop Optional cancellation token.
     * @return Future for the entry names.
     */
    [[nodiscard]] std::future<std::vector<std::string>> ListAsync(
        std::string_view path = {},
        Net::StopToken  stop = {}) const;

    /**
     * @brief Start the operation and report its outcome on the shared Net callback thread.
     * @param onComplete Owned callback for the completed outcome.
     * @param path Directory path copied before returning.
     * @param stop Optional cancellation token.
     * @return Future settled after the callback returns, carrying any operation or callback failure.
     */
    std::future<void> ListWithCallback(
        AsyncCallback<std::vector<std::string>> onComplete,
        std::string_view path = {},
        Net::StopToken stop = {}) const;

private:

    /**
     * @brief Submit with the selected completion.
     * @param path Relative path copied before returning.
     * @param stop Optional cancellation token.
     * @param completion Owned result endpoint.
     */
    void StartDownload(
        std::string_view path,
        Net::StopToken stop,
        Detail::Completion<std::string> completion) const;

    /**
     * @brief Submit with the selected completion.
     * @param path Relative path copied before returning.
     * @param bytes File content copied before returning.
     * @param stop Optional cancellation token.
     * @param completion Owned result endpoint.
     */
    void StartUpload(
        std::string_view path,
        std::string_view bytes,
        Net::StopToken stop,
        Detail::Completion<void> completion) const;

    /**
     * @brief Submit with the selected completion.
     * @param path Directory path copied before returning.
     * @param stop Optional cancellation token.
     * @param completion Owned result endpoint.
     */
    void StartList(
        std::string_view path,
        Net::StopToken stop,
        Detail::Completion<std::vector<std::string>> completion) const;


    struct Impl;

    /**
     * @brief Share and authentication settings shared with pending operations.
     */
    std::shared_ptr<const Impl> impl_;
};

}  // namespace Net

#endif  // NXR_NET_PROTOCOL_SMB_CLIENT_H
