/**
 * @file ftp-transport.h
 * @brief Applies the FTP or FTPS TLS policy.
 */

#ifndef NXR_NET_PROTOCOL_FTP_FTP_TRANSPORT_H
#define NXR_NET_PROTOCOL_FTP_FTP_TRANSPORT_H

#include "../../core/curl-support.h"
#include "../../core/transfer-options.h"

namespace Net::Detail {

/**
 * @brief Applies the FTP or FTPS TLS policy.
 * @param handle Configured libcurl easy handle to update.
 * @param options Transfer protection and authentication settings.
 */
void ConfigureFtp(CURL* handle, const TransferOptions& options);

}  // namespace Net::Detail

#endif  // NXR_NET_PROTOCOL_FTP_FTP_TRANSPORT_H
