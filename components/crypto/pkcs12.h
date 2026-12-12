/**
 * @file pkcs12.h
 * @brief Reading PKCS#12 private key and certificate bundles.
 */

#ifndef XOS_CRYPTO_PKCS12_H
#define XOS_CRYPTO_PKCS12_H

#include "crypto-features.h"

#if XOS_CRYPTO_HAS_BACKEND

#include "x509-certificate.h"

namespace XOS::Crypto {

/**
 * @brief Private key and certificates within a PKCS#12 bundle.
 */
struct Pkcs12Bundle {
    std::optional<KeyObject>       private_key_;  // First private key, if present.
    std::optional<X509Certificate> certificate_;  // Certificate matching the private key.
    std::vector<X509Certificate>   additional_;   // Remaining certificates.
};

/**
 * @brief Parses a DER-encoded PKCS#12 bundle.
 * @param bundle DER PKCS#12 data.
 * @param passphrase UTF-8 passphrase without embedded NUL bytes.
 * @return Bundle contents.
 */
[[nodiscard]] Pkcs12Bundle ParsePKCS12(ByteView bundle, std::string_view passphrase = {});

}  // namespace XOS::Crypto

#endif  // XOS_CRYPTO_HAS_BACKEND

#endif
