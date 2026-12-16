/**
 * @file cipher.h
 * @brief Optional authenticated encryption for protected page contents.
 */

#ifndef STRATA_FS_CIPHER_H
#define STRATA_FS_CIPHER_H

#include "key-store.h"
#include "database/database.h"

namespace XOS::Strata::Detail {

/**
 * @brief Generate independent random key material and register it outside the volume.
 * @param db First validation or cryptographic error.
 * @param keys Trusted vault for this volume.
 * @return Public identifier of the new file key.
 */
std::string NewSecret(Database& db, KeyStore& keys);

/**
 * @brief Seal a page with AES-256-GCM or verify it before releasing plaintext.
 * @param db First validation or cryptographic error.
 * @param keys Trusted vault for this volume.
 * @param id Opaque external key identifier.
 * @param input Source bytes borrowed during the call.
 * @param seal True to encrypt, false to authenticate and decrypt.
 * @return Owned ciphertext envelope or verified plaintext.
 */
Bytes Crypt(Database& db, KeyStore& keys, const std::string& id, ByteView input, bool seal);
}

#endif
