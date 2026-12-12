/**
 * @file crypto.h
 * @brief Public entry point for the XOS native cryptography library.
 */

#ifndef XOS_CRYPTO_CRYPTO_H
#define XOS_CRYPTO_CRYPTO_H

#include "crypto-features.h"
#include "system-support.h"
#include "provider.h"

#if XOS_CRYPTO_HAS_BACKEND
#include "aead.h"
#include "async.h"
#include "certificate.h"
#include "cipheriv.h"
#include "constants.h"
#include "decipheriv.h"
#include "diffie-hellman.h"
#include "ecdh.h"
#include "encapsulation.h"
#include "factories.h"
#include "hash.h"
#include "hmac.h"
#include "jwk.h"
#include "kdf.h"
#include "key-pair.h"
#include "pkcs12.h"
#include "prime.h"
#include "random.h"
#include "rsa.h"
#include "sign.h"
#include "signature.h"
#include "verify.h"
#include "x509-certificate.h"
#endif

#endif
