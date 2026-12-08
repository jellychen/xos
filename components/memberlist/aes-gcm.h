/**
 * @file aes-gcm.h
 * @brief AES-GCM for authenticated memberlist transport messages.
 */

#ifndef XOS_MEMBERLIST_AES_GCM_H
#define XOS_MEMBERLIST_AES_GCM_H

#include "backend-types.h"

#include <optional>
#include <span>

namespace XOS::Memberlist::Detail {

/**
 * @brief Encrypts data and appends the full AES-GCM authentication tag.
 * @param key AES key of 16, 24 or 32 bytes.
 * @param nonce Unique random 12-byte nonce for this key.
 * @param input Plaintext to encrypt.
 * @param aad Associated data included in authentication.
 * @return Ciphertext and tag, or nullopt for invalid input.
 */
std::optional<Bytes> Seal(
    std::span<const std::uint8_t>     key,
    std::span<const std::uint8_t, 12> nonce,
    std::span<const std::uint8_t>     input,
    std::span<const std::uint8_t>     aad);

/**
 * @brief Authenticates a tagged AES-GCM ciphertext and returns the decrypted data.
 * @param key AES key of 16, 24 or 32 bytes.
 * @param nonce Nonce transmitted with the encrypted bytes.
 * @param input Ciphertext followed by a 16-byte tag.
 * @param aad Original associated data.
 * @return Authenticated plaintext, or nullopt for invalid input or tag.
 */
std::optional<Bytes> Open(
    std::span<const std::uint8_t>     key,
    std::span<const std::uint8_t, 12> nonce,
    std::span<const std::uint8_t>     input,
    std::span<const std::uint8_t>     aad);

}

#endif
