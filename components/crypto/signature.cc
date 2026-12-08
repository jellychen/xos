/**
 * @file signature.cc
 * @brief Provider signing, verification, and IEEE P1363 conversion.
 */

#include "signature.h"

#include "key-access.h"

#include <stdexcept>

#include <openssl/core_names.h>
#include <openssl/ec.h>
#include <openssl/rsa.h>

namespace XOS::Crypto {

namespace {

using DsaSignature = Detail::Handle<ECDSA_SIG, ECDSA_SIG_free>;

/**
 * @brief Gets the size of each integer in a P1363 signature.
 * @param key EC or DSA key.
 * @return Size in bytes, or zero for other key families.
 */
std::size_t ComponentWidth(EVP_PKEY* key) {
    const char* parameter = nullptr;
    if (EVP_PKEY_is_a(key, "EC") == 1) {
        parameter = OSSL_PKEY_PARAM_EC_ORDER;
    } else if (EVP_PKEY_is_a(key, "DSA") == 1) {
        parameter = OSSL_PKEY_PARAM_FFC_Q;
    }
    if (!parameter) {
        return 0;
    }
    BIGNUM*              raw    = nullptr;
    const int            result = EVP_PKEY_get_bn_param(key, parameter, &raw);
    const Detail::BigNum number(raw);
    Detail::Check(result, "read signature component width");
    return static_cast<std::size_t>(BN_num_bytes(number.get()));
}

/**
 * @brief Converts a provider DER signature to fixed-width components.
 * @param signature DER signature.
 * @param width Width of r and s in bytes, or zero to leave the signature in DER.
 * @return Encoded signature.
 */
Bytes ToP1363(Bytes signature, std::size_t width) {
    if (width == 0) {
        return signature;
    }
    const auto*        cursor = signature.data();
    const DsaSignature decoded(d2i_ECDSA_SIG(nullptr, &cursor, Detail::IntSize(signature.size())));
    if (!decoded || cursor != signature.data() + signature.size()) {
        Detail::Fail("decode provider signature");
    }
    const BIGNUM* r = nullptr;
    const BIGNUM* s = nullptr;
    ECDSA_SIG_get0(decoded.get(), &r, &s);
    Bytes      output(width * 2);
    const auto count = Detail::IntSize(width);
    if (BN_bn2binpad(r, output.data(), count) != count ||
        BN_bn2binpad(s, output.data() + width, count) != count) {
        Detail::Fail("encode IEEE P1363 signature");
    }
    return output;
}

/**
 * @brief Reconstructs the ASN.1 sequence required by the provider.
 * @param signature Two fixed-width signature components.
 * @param width Width of each component in bytes.
 * @return DER signature.
 */
Bytes ToDer(ByteView signature, std::size_t width) {
    auto               r = Detail::ReadNumber(signature.first(width));
    auto               s = Detail::ReadNumber(signature.subspan(width));
    const DsaSignature decoded(ECDSA_SIG_new());
    if (!decoded) {
        Detail::Fail("allocate signature");
    }
    Detail::Check(ECDSA_SIG_set0(decoded.get(), r.get(), s.get()), "set signature components");
    static_cast<void>(r.release());
    static_cast<void>(s.release());
    const int length = i2d_ECDSA_SIG(decoded.get(), nullptr);
    if (length <= 0) {
        Detail::Fail("size DER signature");
    }
    Bytes output(static_cast<std::size_t>(length));
    auto* cursor = output.data();
    if (i2d_ECDSA_SIG(decoded.get(), &cursor) != length) {
        Detail::Fail("encode DER signature");
    }
    return output;
}

/**
 * @brief Applies optional RSA parameters after initializing the signature operation.
 * @param context Initialized signing or verification context.
 * @param options Requested signature settings.
 */
void Configure(EVP_PKEY_CTX* context, const SignatureOptions& options) {
    if (options.padding_) {
        Detail::Check(
            EVP_PKEY_CTX_set_rsa_padding(context, *options.padding_), "set signature padding");
    }
    if (options.salt_length_) {
        Detail::Check(
            EVP_PKEY_CTX_set_rsa_pss_saltlen(context, *options.salt_length_),
            "set signature salt length");
    }
}

#if XOS_CRYPTO_HAS_HASH
/**
 * @brief Initializes a key context for a precomputed digest.
 * @param sign True to initialize signing, false for verification.
 * @param key Provider key.
 * @param algorithm Digest name.
 * @param options Signature options.
 * @return Initialized context.
 */
Detail::KeyContext DigestOperation(
    bool                    sign,
    EVP_PKEY*               key,
    std::string_view        algorithm,
    const SignatureOptions& options) {
    Detail::KeyContext context(EVP_PKEY_CTX_new_from_pkey(nullptr, key, nullptr));
    const auto         name   = Detail::Name(algorithm);
    const auto         digest = Detail::FetchDigest(name.c_str());
    if (!context) {
        Detail::Fail("allocate prehashed signature operation");
    }
    Detail::Check(
        sign ? EVP_PKEY_sign_init(context.get()) : EVP_PKEY_verify_init(context.get()),
        "initialize prehashed signature operation");
    Configure(context.get(), options);
    Detail::Check(
        EVP_PKEY_CTX_set_signature_md(context.get(), digest.get()), "set signature digest");
    return context;
}
#endif

/**
 * @brief Initializes one-shot message signing or verification.
 * @param sign True to initialize signing, false for verification.
 * @param key Provider key.
 * @param algorithm Digest name or empty for a pure signature scheme.
 * @param options Signature options.
 * @return Initialized digest context.
 */
Detail::DigestContext MessageOperation(
    bool                    sign,
    EVP_PKEY*               key,
    std::string_view        algorithm,
    const SignatureOptions& options) {
    const auto name = algorithm.empty() ? std::string{} : Detail::Name(algorithm);
    const auto digest =
        name.empty() ? Detail::DigestAlgorithm{} : Detail::FetchDigest(name.c_str());
    const auto*           md = digest ? EVP_MD_get0_name(digest.get()) : nullptr;
    Detail::DigestContext context(EVP_MD_CTX_new());
    if (!context) {
        Detail::Fail("allocate message signature context");
    }
    EVP_PKEY_CTX* keyContext = nullptr;
    const int     initialized =
        sign ? EVP_DigestSignInit_ex(context.get(), &keyContext, md, nullptr, nullptr, key, nullptr)
                 : EVP_DigestVerifyInit_ex(
                   context.get(), &keyContext, md, nullptr, nullptr, key, nullptr);
    Detail::Check(initialized, "initialize message signature operation");
    Configure(keyContext, options);
    return context;
}

/**
 * @brief Rejects key categories that cannot contain private signature material.
 * @param key Candidate signing key.
 * @return Borrowed private provider key.
 */
EVP_PKEY* PrivateKey(const KeyObject& key) {
    if (key.Type() != KeyType::PRIVATE) {
        throw std::invalid_argument("signing requires a private key");
    }
    return Detail::KeyAccess::Get(key);
}

}  // namespace

/**
 * @brief Signs a complete message through the selected signature provider.
 * @param algorithm Optional digest name.
 * @param data Message bytes.
 * @param key Private key.
 * @param options Signature options.
 * @return Encoded signature.
 */
Bytes SignData(
    std::string_view        algorithm,
    ByteView                data,
    const KeyObject&        key,
    const SignatureOptions& options) {
    Detail::Begin();
    auto*       nativeKey = PrivateKey(key);
    const auto  width     = options.ieee_p1363_ ? ComponentWidth(nativeKey) : 0;
    auto        context   = MessageOperation(true, nativeKey, algorithm, options);
    std::size_t length    = 0;
    Detail::Check(
        EVP_DigestSign(context.get(), nullptr, &length, Detail::Data(data), data.size()),
        "size message signature");
    Bytes signature(length);
    Detail::Check(
        EVP_DigestSign(context.get(), signature.data(), &length, Detail::Data(data), data.size()),
        "sign message");
    signature.resize(length);
    return ToP1363(std::move(signature), width);
}

/**
 * @brief Verifies a complete message and distinguishes a mismatch from an initialization error.
 * @param algorithm Optional digest name.
 * @param data Message bytes.
 * @param key Public or private verification key.
 * @param signature Encoded signature.
 * @param options Signature options.
 * @return True for a valid signature.
 */
bool VerifyData(
    std::string_view        algorithm,
    ByteView                data,
    const KeyObject&        key,
    ByteView                signature,
    const SignatureOptions& options) {
    Detail::Begin();
    auto*      nativeKey = Detail::KeyAccess::Get(key);
    auto       context   = MessageOperation(false, nativeKey, algorithm, options);
    const auto width     = options.ieee_p1363_ ? ComponentWidth(nativeKey) : 0;
    if (width != 0 && signature.size() != 2 * width) {
        return false;
    }
    const auto     der    = width != 0 ? ToDer(signature, width) : Bytes{};
    const ByteView input  = width != 0 ? ByteView(der) : signature;
    const int      result = EVP_DigestVerify(
        context.get(), Detail::Data(input), input.size(), Detail::Data(data), data.size());
    Detail::Begin();
    return result == 1;
}

#if XOS_CRYPTO_HAS_HASH
/**
 * @brief Signs an incremental digest without retaining the original message.
 * @param algorithm Digest name.
 * @param digest Final digest bytes.
 * @param key Signing private key.
 * @param options Signature options.
 * @return Encoded signature.
 */
Bytes Detail::SignDigest(
    std::string_view        algorithm,
    ByteView                digest,
    const KeyObject&        key,
    const SignatureOptions& options) {
    Begin();
    auto*       nativeKey = PrivateKey(key);
    const auto  width     = options.ieee_p1363_ ? ComponentWidth(nativeKey) : 0;
    auto        context   = DigestOperation(true, nativeKey, algorithm, options);
    std::size_t size      = 0;
    Check(
        EVP_PKEY_sign(context.get(), nullptr, &size, Data(digest), digest.size()),
        "size digest signature");
    Bytes signature(size);
    Check(
        EVP_PKEY_sign(context.get(), signature.data(), &size, Data(digest), digest.size()),
        "sign digest");
    signature.resize(size);
    return ToP1363(std::move(signature), width);
}

/**
 * @brief Checks the supplied signature against an incremental digest.
 * @param algorithm Digest name.
 * @param digest Final digest bytes.
 * @param key Verification key.
 * @param signature Encoded signature.
 * @param options Signature options.
 * @return True for a valid signature.
 */
bool Detail::VerifyDigest(
    std::string_view        algorithm,
    ByteView                digest,
    const KeyObject&        key,
    ByteView                signature,
    const SignatureOptions& options) {
    Begin();
    auto*      nativeKey = KeyAccess::Get(key);
    auto       context   = DigestOperation(false, nativeKey, algorithm, options);
    const auto width     = options.ieee_p1363_ ? ComponentWidth(nativeKey) : 0;
    if (width != 0 && signature.size() != 2 * width) {
        return false;
    }
    const auto     der   = width != 0 ? ToDer(signature, width) : Bytes{};
    const ByteView input = width != 0 ? ByteView(der) : signature;
    const int      result =
        EVP_PKEY_verify(context.get(), Data(input), input.size(), Data(digest), digest.size());
    Begin();
    return result == 1;
}
#endif

}  // namespace XOS::Crypto
