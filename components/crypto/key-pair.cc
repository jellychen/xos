/**
 * @file key-pair.cc
 * @brief Provider-backed asymmetric key generation.
 */

#include "key-pair.h"

#include "detail/key-access.h"

#include <stdexcept>

#include <openssl/core_names.h>
#include <openssl/dsa.h>
#include <openssl/rsa.h>

namespace XOS::Crypto {

namespace {

/**
 * @brief Generates DSA domain parameters before creating a DSA key.
 * @param context Initial DSA provider context.
 * @param options Requested DSA domain sizes.
 * @return Key containing only DSA domain parameters.
 */
Detail::Key DsaParameters(EVP_PKEY_CTX* context, const KeyGenOptions& options) {
    Detail::Check(EVP_PKEY_paramgen_init(context), "start DSA parameter generation");
    Detail::Check(
        EVP_PKEY_CTX_set_dsa_paramgen_bits(context, options.modulus_length_),
        "set DSA modulus length");
    if (options.divisor_length_ != 0) {
        Detail::Check(
            EVP_PKEY_CTX_set_dsa_paramgen_q_bits(context, options.divisor_length_),
            "set DSA divisor length");
    }
    EVP_PKEY*   raw    = nullptr;
    const int   result = EVP_PKEY_generate(context, &raw);
    Detail::Key parameters(raw);
    Detail::Check(result, "generate DSA parameters");
    return parameters;
}

}  // namespace

/**
 * @brief Selects algorithm parameters and produces a public-only export of the generated key.
 * @param type Key type name.
 * @param options Family-specific parameters.
 * @return Public and private key handles.
 */
KeyPair GenerateKeyPairSync(std::string_view type, const KeyGenOptions& options) {
    Detail::Begin();
    const auto         name = Detail::Name(type);
    Detail::KeyContext context(EVP_PKEY_CTX_new_from_name(nullptr, name.c_str(), nullptr));
    if (!context) {
        Detail::Fail("fetch key generator");
    }
    if (type == "dsa") {
        const auto parameters = DsaParameters(context.get(), options);
        context.reset(EVP_PKEY_CTX_new_from_pkey(nullptr, parameters.get(), nullptr));
        if (!context) {
            Detail::Fail("allocate DSA key generator");
        }
    }
    Detail::Check(EVP_PKEY_keygen_init(context.get()), "start key generation");
    if (type == "rsa" || type == "rsa-pss") {
        const Detail::BigNum exponent(BN_new());
        if (!exponent) {
            Detail::Fail("allocate RSA exponent");
        }
        Detail::Check(BN_set_word(exponent.get(), options.public_exponent_), "set RSA exponent");
        Detail::Check(
            EVP_PKEY_CTX_set1_rsa_keygen_pubexp(context.get(), exponent.get()),
            "configure RSA exponent");
        Detail::Check(
            EVP_PKEY_CTX_set_rsa_keygen_bits(context.get(), options.modulus_length_),
            "set RSA modulus length");
    }
    if (type == "rsa-pss") {
        if (!options.hash_algorithm_.empty()) {
            const auto digest = Detail::Name(options.hash_algorithm_);
            Detail::Check(
                EVP_PKEY_CTX_set_rsa_pss_keygen_md_name(context.get(), digest.c_str(), nullptr),
                "set RSA-PSS digest");
        }
        if (!options.mgf1_hash_algorithm_.empty()) {
            const auto digest = Detail::Name(options.mgf1_hash_algorithm_);
            Detail::Check(
                EVP_PKEY_CTX_set_rsa_pss_keygen_mgf1_md_name(context.get(), digest.c_str()),
                "set RSA-PSS MGF1 digest");
        }
        if (options.salt_length_) {
            Detail::Check(
                EVP_PKEY_CTX_set_rsa_pss_keygen_saltlen(context.get(), *options.salt_length_),
                "set RSA-PSS salt length");
        }
    }
    if (type == "ec" || type == "dh" || type == "dhx") {
        const auto group = Detail::Name(options.named_curve_);
        Detail::Check(EVP_PKEY_CTX_set_group_name(context.get(), group.c_str()), "set key group");
    }
    if (type == "ec" && options.explicit_ec_parameters_) {
        char       encoding[] = "explicit";
        OSSL_PARAM params[]   = {
            OSSL_PARAM_construct_utf8_string(OSSL_PKEY_PARAM_EC_ENCODING, encoding, 0),
            OSSL_PARAM_construct_end(),
        };
        Detail::Check(EVP_PKEY_CTX_set_params(context.get(), params), "set EC parameter encoding");
    }
    EVP_PKEY*   raw    = nullptr;
    const int   result = EVP_PKEY_generate(context.get(), &raw);
    Detail::Key key(raw);
    Detail::Check(result, "generate key pair");
    auto privateKey = Detail::KeyAccess::Adopt(std::move(key), KeyType::PRIVATE);
    return {CreatePublicKey(privateKey), std::move(privateKey)};
}

}  // namespace XOS::Crypto
