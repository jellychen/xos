/**
 * @file key-access.h
 * @brief Internal access to opaque key objects.
 */

#ifndef XOS_CRYPTO_DETAIL_KEY_ACCESS_H
#define XOS_CRYPTO_DETAIL_KEY_ACCESS_H

#include "key-object.h"
#include "openssl-support.h"

namespace XOS::Crypto::Detail {

/**
 * @brief Bridges immutable public key handles to backend operations.
 */
class KeyAccess {
public:

    /**
     * @brief Takes ownership of a provider key.
     * @param key Owned provider handle.
     * @param type Public or private.
     * @return Managed asymmetric key object.
     */
    static KeyObject Adopt(Key key, KeyType type);

    /**
     * @brief Borrows the native asymmetric key for a provider operation.
     * @param key Live asymmetric key object.
     * @return Borrowed provider handle.
     */
    static EVP_PKEY* Get(const KeyObject& key);

    /**
     * @brief Borrows raw symmetric bytes without making an export copy.
     * @param key Live symmetric key object.
     * @return Borrowed secret bytes.
     */
    static ByteView Secret(const KeyObject& key);

    /**
     * @brief Moves secret bytes into a key object.
     * @param bytes Temporary secret bytes to transfer.
     * @return Managed secret key.
     */
    static KeyObject AdoptSecret(Bytes&& bytes);
};

}  // namespace XOS::Crypto::Detail

#endif
