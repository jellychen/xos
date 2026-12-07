/**
 * @file curl-transfer.h
 * @brief Internal libcurl transport configuration for file and message protocols.
 */

#ifndef NXR_NET_DETAIL_CURL_TRANSFER_H
#define NXR_NET_DETAIL_CURL_TRANSFER_H

#include "stop-token.h"
#include "curl-support.h"
#include "transfer-options.h"


namespace Net::Detail {

/**
 * @brief Check transfer limits before opening a connection.
 * @param options Configured transfer options.
 * @throws std::invalid_argument If a limit or credential is invalid.
 */
void ValidateTransferOptions(const TransferOptions& options);

/**
 * @brief Configure a libcurl handle for one absolute URL.
 * @param options Transfer limits, authentication and trust.
 * @param url Absolute service URL.
 * @param protocols Comma-separated protocol allowlist.
 * @param stop Token borrowed for the transfer's lifetime.
 * @param error libcurl error buffer that outlives the handle.
 * @return Configured easy handle.
 */
EasyHandle ConfigureTransfer(
    const TransferOptions& options,
    const std::string&     url,
    const char*            protocols,
    const Net::StopToken& stop,
    char*                  error);

/**
 * @brief Interpret a file or message transfer outcome.
 * @param result libcurl transfer result.
 * @param error Diagnostic buffer.
 * @param stop Cancellation token for the transfer.
 * @throws Error If the operation was cancelled, exceeded its byte limit or failed.
 */
void CheckTransferResult(CURLcode result, const char* error, const Net::StopToken& stop);

}  // namespace Net::Detail

#endif  // NXR_NET_DETAIL_CURL_TRANSFER_H
