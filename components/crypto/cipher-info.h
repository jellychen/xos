/**
 * @file cipher-info.h
 * @brief Properties of a provider cipher.
 */

#ifndef XOS_CRYPTO_CIPHER_INFO_H
#define XOS_CRYPTO_CIPHER_INFO_H

#include <string>

namespace XOS::Crypto {

/**
 * @brief Sizes and identifiers associated with one cipher configuration.
 */
struct CipherInfo {
    std::string name_;  // Lowercase OpenSSL short name.
    std::string mode_;  // Cipher mode.
    int         nid_;   // OpenSSL numeric identifier, zero for algorithms without an identifier.
    int         block_size_;  // Cipher block size in bytes.
    int         iv_length_;   // Initialization vector length in bytes.
    int         key_length_;  // Key length in bytes.
};

}  // namespace XOS::Crypto

#endif
