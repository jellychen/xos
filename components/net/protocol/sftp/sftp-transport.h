/**
 * @file sftp-transport.h
 * @brief Applies SFTP host-key verification and private-key options.
 */

#ifndef NXR_NET_PROTOCOL_SFTP_SFTP_TRANSPORT_H
#define NXR_NET_PROTOCOL_SFTP_SFTP_TRANSPORT_H

#include "../../core/curl-support.h"
#include "../../core/transfer-options.h"

namespace Net::Detail {

/**
 * @brief Applies SFTP host-key verification and private-key options.
 * @param handle Configured libcurl easy handle to update.
 * @param options Transfer protection and authentication settings.
 */
void ConfigureSftp(CURL* handle, const TransferOptions& options);

}  // namespace Net::Detail

#endif  // NXR_NET_PROTOCOL_SFTP_SFTP_TRANSPORT_H
