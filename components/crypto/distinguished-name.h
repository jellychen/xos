/**
 * @file distinguished-name.h
 * @brief Lossless X.509 distinguished name and its decoded attributes.
 */

#ifndef XOS_CRYPTO_DISTINGUISHED_NAME_H
#define XOS_CRYPTO_DISTINGUISHED_NAME_H

#include "bytes.h"

#include <optional>
#include <string>
#include <utility>

namespace XOS::Crypto {

/**
 * @brief A relative distinguished name with its ordered OID and optional UTF-8 value pairs.
 */
using RelativeDistinguishedName = std::vector<std::pair<std::string, std::optional<std::string>>>;

/**
 * @brief DER name and its components grouped into relative distinguished names.
 */
struct DistinguishedName {
    Bytes                                  raw_;   // Complete name DER.
    std::vector<RelativeDistinguishedName> rdns_;  // Groups in certificate order.
};

}  // namespace XOS::Crypto

#endif
