/**
 * @file certificate-extension.h
 * @brief Raw X.509 extension metadata.
 */

#ifndef XOS_CRYPTO_CERTIFICATE_EXTENSION_H
#define XOS_CRYPTO_CERTIFICATE_EXTENSION_H

#include "bytes.h"

#include <string>

namespace XOS::Crypto {

/**
 * @brief An extension entry in its original position in a certificate.
 */
struct CertificateExtension {
    std::string oid_;       // Dotted-decimal object identifier.
    bool        critical_;  // Whether consumers must understand the extension.
    Bytes       value_;     // Octets in the extnValue field, excluding its ASN.1 wrapper.
};

}  // namespace XOS::Crypto

#endif
