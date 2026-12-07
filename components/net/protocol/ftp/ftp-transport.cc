/**
 * @file ftp-transport.cc
 * @brief Applies the FTP or FTPS TLS policy.
 */

#include "ftp-transport.h"

namespace Net::Detail {

/**
 * @brief Applies the FTP or FTPS TLS policy.
 * @param handle Configured libcurl easy handle to update.
 * @param options Transfer protection and authentication settings.
 */
void ConfigureFtp(CURL* handle, const TransferOptions& options) {
    SetOption(
        handle,
        CURLOPT_USE_SSL,
        static_cast<long>(options.require_tls_ ? CURLUSESSL_ALL : CURLUSESSL_NONE));
}

}  // namespace Net::Detail
