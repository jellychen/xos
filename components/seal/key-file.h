/**
 * @file key-file.h
 * @brief Shared bounded PEM readers for file and string signatures.
 */

#ifndef XOS_SEAL_KEY_FILE_H
#define XOS_SEAL_KEY_FILE_H

#include "seal.h"

namespace XOS::Seal::Detail {

/**
 * @brief Reads a private PEM key for signing.
 * @param path Private key location.
 * @return Owned signing key.
 * @throws std::exception On read or decoding failure.
 */
[[nodiscard]] Crypto::KeyObject LoadPrivate(const Path& path);

/**
 * @brief Reads a public PEM key for verification.
 * @param path Trusted SPKI key location.
 * @return Owned verification key.
 * @throws std::exception On read or decoding failure.
 */
[[nodiscard]] Crypto::KeyObject LoadPublic(const Path& path);

}

#endif
