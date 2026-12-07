/**
 * @file jwk.cc
 * @brief RFC 7517 and RFC 8037 key material conversion.
 */

#include "jwk.h"

#include "detail/key-access.h"

#include <array>
#include <stdexcept>

#include <openssl/core_names.h>
#include <openssl/param_build.h>

namespace XOS::Crypto {

namespace {

constexpr std::string_view kBase64 =
    "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
constexpr std::array kRsaMembers{
    std::pair{ "n",            OSSL_PKEY_PARAM_RSA_N},
    std::pair{ "e",            OSSL_PKEY_PARAM_RSA_E},
    std::pair{ "d",            OSSL_PKEY_PARAM_RSA_D},
    std::pair{ "p",      OSSL_PKEY_PARAM_RSA_FACTOR1},
    std::pair{ "q",      OSSL_PKEY_PARAM_RSA_FACTOR2},
    std::pair{"dp",    OSSL_PKEY_PARAM_RSA_EXPONENT1},
    std::pair{"dq",    OSSL_PKEY_PARAM_RSA_EXPONENT2},
    std::pair{"qi", OSSL_PKEY_PARAM_RSA_COEFFICIENT1},
};
constexpr std::array kCurves{
    std::pair{    "P-256", "prime256v1"},
    std::pair{    "P-384",  "secp384r1"},
    std::pair{    "P-521",  "secp521r1"},
    std::pair{"secp256k1",  "secp256k1"},
};

/**
 * @brief Owns decoded key material until a provider has copied it.
 */
struct KeyBytes {
    Bytes bytes_;  // Temporary decoded material.

    /**
     * @brief Clears decoded key data before its allocation is released.
     */
    ~KeyBytes() {
        if (!bytes_.empty()) {
            OPENSSL_cleanse(bytes_.data(), bytes_.size());
        }
    }
};

/**
 * @brief Encodes binary data using the JWK base64url alphabet and no padding.
 * @param bytes Input bytes.
 * @return Encoded text.
 */
std::string Base64Url(ByteView bytes) {
    std::string   output;
    std::uint32_t buffer  = 0;
    unsigned int  pending = 0;
    for (const auto byte : bytes) {
        buffer = (buffer << 8) | byte;
        pending += 8;
        while (pending >= 6) {
            pending -= 6;
            output.push_back(kBase64[(buffer >> pending) & 63]);
        }
    }
    if (pending != 0) {
        output.push_back(kBase64[(buffer << (6 - pending)) & 63]);
    }
    return output;
}

/**
 * @brief Rejects non-canonical base64url and decodes its complete bytes.
 * @param encoded Base64url text.
 * @return Decoded bytes.
 */
Bytes FromBase64Url(std::string_view encoded) {
    if (encoded.size() % 4 == 1) {
        throw std::invalid_argument("invalid JWK base64url length");
    }
    // Validate before allocating any decoded key material.
    if (encoded.find_first_not_of(kBase64) != std::string_view::npos) {
        throw std::invalid_argument("invalid JWK base64url character");
    }
    const auto tail = encoded.size() % 4;
    if ((tail == 2 && (kBase64.find(encoded.back()) & 15) != 0) ||
        (tail == 3 && (kBase64.find(encoded.back()) & 3) != 0)) {
        throw std::invalid_argument("invalid JWK base64url final bits");
    }
    Bytes output;
    output.reserve(encoded.size() / 4 * 3 + (tail == 0 ? 0 : tail - 1));
    std::uint32_t buffer  = 0;
    unsigned int  pending = 0;
    for (const char digit : encoded) {
        buffer = (buffer << 6) | static_cast<std::uint32_t>(kBase64.find(digit));
        pending += 6;
        if (pending >= 8) {
            pending -= 8;
            output.push_back(static_cast<std::uint8_t>(buffer >> pending));
        }
    }
    return output;
}

/**
 * @brief Looks up a required string member.
 * @param jwk Key fields.
 * @param name Field name.
 * @return Borrowed member text.
 */
std::string_view Required(const Jwk& jwk, std::string_view name) {
    const auto found = jwk.find(name);
    if (found == jwk.end()) {
        throw std::invalid_argument("missing JWK member " + std::string(name));
    }
    return found->second;
}

/**
 * @brief Creates and validates an asymmetric key using a provider parameter builder.
 * @param name OpenSSL key type.
 * @param builder Complete set of key parameters.
 * @param privateKey Whether the key must include the private component.
 * @return Managed key object.
 */
KeyObject FromParams(const char* name, OSSL_PARAM_BLD* builder, bool privateKey) {
    const Detail::KeyContext context(EVP_PKEY_CTX_new_from_name(nullptr, name, nullptr));
    const Detail::Handle<OSSL_PARAM, OSSL_PARAM_free> parameters(OSSL_PARAM_BLD_to_param(builder));
    if (!context || !parameters) {
        Detail::Fail("allocate JWK import context");
    }
    Detail::Check(EVP_PKEY_fromdata_init(context.get()), "initialize JWK import");
    EVP_PKEY* raw    = nullptr;
    const int result = EVP_PKEY_fromdata(
        context.get(), &raw, privateKey ? EVP_PKEY_KEYPAIR : EVP_PKEY_PUBLIC_KEY, parameters.get());
    Detail::Key key(raw);
    Detail::Check(result, "import JWK parameters");
    const Detail::KeyContext check(EVP_PKEY_CTX_new_from_pkey(nullptr, key.get(), nullptr));
    if (!check) {
        Detail::Fail("allocate JWK validation context");
    }
    Detail::Check(
        privateKey ? EVP_PKEY_pairwise_check(check.get()) : EVP_PKEY_public_check(check.get()),
        "validate JWK key material");
    return Detail::KeyAccess::Adopt(
        std::move(key), privateKey ? KeyType::PRIVATE : KeyType::PUBLIC);
}

/**
 * @brief Imports the two public RSA integers and optional complete private CRT parameters.
 * @param jwk JWK members.
 * @param privateKey Whether private members are required.
 * @return Loaded RSA key.
 */
KeyObject ImportRsa(const Jwk& jwk, bool privateKey) {
    const Detail::Handle<OSSL_PARAM_BLD, OSSL_PARAM_BLD_free> builder(OSSL_PARAM_BLD_new());
    if (!builder) {
        Detail::Fail("allocate RSA JWK parameters");
    }
    std::array<Detail::BigNum, kRsaMembers.size()> numbers;
    const auto                                     count = privateKey ? kRsaMembers.size() : 2u;
    for (std::size_t index = 0; index < count; ++index) {
        const auto& [member, parameter] = kRsaMembers[index];
        const KeyBytes bytes{FromBase64Url(Required(jwk, member))};
        if (bytes.bytes_.empty() || bytes.bytes_.front() == 0) {
            throw std::invalid_argument("invalid RSA JWK integer");
        }
        numbers[index] = Detail::ReadNumber(bytes.bytes_);
        Detail::Check(
            OSSL_PARAM_BLD_push_BN(builder.get(), parameter, numbers[index].get()),
            "build RSA JWK parameter");
    }
    return FromParams("RSA", builder.get(), privateKey);
}

/**
 * @brief Resolves a JOSE EC name and its fixed coordinate byte width.
 * @param curve JOSE curve.
 * @return Provider curve name and byte width.
 */
std::pair<const char*, std::size_t> EcCurve(std::string_view curve) {
    for (std::size_t index = 0; index < kCurves.size(); ++index) {
        if (curve == kCurves[index].first) {
            constexpr std::array<std::size_t, 4> kWidths{32, 48, 66, 32};
            return {kCurves[index].second, kWidths[index]};
        }
    }
    throw std::invalid_argument("unsupported EC JWK curve");
}

/**
 * @brief Imports an EC public point and optional private scalar.
 * @param jwk JWK members.
 * @param privateKey Whether a scalar is required.
 * @return Loaded EC key.
 */
KeyObject ImportEc(const Jwk& jwk, bool privateKey) {
    const auto [name, width] = EcCurve(Required(jwk, "crv"));
    const auto x             = FromBase64Url(Required(jwk, "x"));
    const auto y             = FromBase64Url(Required(jwk, "y"));
    if (x.size() != width || y.size() != width) {
        throw std::invalid_argument("invalid EC JWK coordinate size");
    }
    Bytes point{4};
    point.insert(point.end(), x.begin(), x.end());
    point.insert(point.end(), y.begin(), y.end());
    const Detail::Handle<OSSL_PARAM_BLD, OSSL_PARAM_BLD_free> builder(OSSL_PARAM_BLD_new());
    if (!builder) {
        Detail::Fail("allocate EC JWK parameters");
    }
    Detail::Check(
        OSSL_PARAM_BLD_push_utf8_string(builder.get(), OSSL_PKEY_PARAM_GROUP_NAME, name, 0),
        "set JWK EC group");
    Detail::Check(
        OSSL_PARAM_BLD_push_octet_string(
            builder.get(), OSSL_PKEY_PARAM_PUB_KEY, point.data(), point.size()),
        "set JWK EC point");
    Detail::BigNum scalar;
    if (privateKey) {
        const KeyBytes bytes{FromBase64Url(Required(jwk, "d"))};
        if (bytes.bytes_.size() != width) {
            throw std::invalid_argument("invalid EC JWK scalar length");
        }
        scalar = Detail::ReadNumber(bytes.bytes_);
        Detail::Check(
            OSSL_PARAM_BLD_push_BN(builder.get(), OSSL_PKEY_PARAM_PRIV_KEY, scalar.get()),
            "set JWK EC scalar");
    }
    return FromParams("EC", builder.get(), privateKey);
}

/**
 * @brief Gets a provider bignum and encodes its unsigned magnitude for JWK.
 * @param key Provider key.
 * @param name Parameter name.
 * @param width Minimum encoded byte width.
 * @return Encoded magnitude.
 */
std::string GetNumber(EVP_PKEY* key, const char* name, std::size_t width = 0) {
    BIGNUM*              raw    = nullptr;
    const int            result = EVP_PKEY_get_bn_param(key, name, &raw);
    const Detail::BigNum number(raw);
    Detail::Check(result, "read JWK integer");
    const KeyBytes encoded{Detail::WriteNumber(number.get(), width)};
    return Base64Url(encoded.bytes_);
}

/**
 * @brief Resolves a provider OKP key name to its spelling in a JWK.
 * @param name Provider key type.
 * @return Canonical JOSE name.
 */
const char* OkpCurve(std::string_view name) {
    if (name == "ed25519" || name == "Ed25519") {
        return "Ed25519";
    }
    if (name == "ed448" || name == "Ed448") {
        return "Ed448";
    }
    if (name == "x25519" || name == "X25519") {
        return "X25519";
    }
    if (name == "x448" || name == "X448") {
        return "X448";
    }
    throw std::invalid_argument("unsupported OKP JWK curve");
}

}  // namespace

/**
 * @brief Imports a JWK of one of the supported key families.
 * @param jwk Key material fields.
 * @return Imported key object.
 */
KeyObject ImportJwk(const Jwk& jwk) {
    Detail::Begin();
    const auto type       = Required(jwk, "kty");
    const bool privateKey = jwk.contains("d");
    if (type == "oct") {
        return Detail::KeyAccess::AdoptSecret(FromBase64Url(Required(jwk, "k")));
    }
    if (type == "RSA") {
        return ImportRsa(jwk, privateKey);
    }
    if (type == "EC") {
        return ImportEc(jwk, privateKey);
    }
    if (type != "OKP") {
        throw std::invalid_argument("unsupported JWK key type");
    }
    const auto* curve       = OkpCurve(Required(jwk, "crv"));
    const auto  publicBytes = FromBase64Url(Required(jwk, "x"));
    if (!privateKey) {
        return CreatePublicKey(publicBytes, "raw", curve);
    }
    const KeyBytes privateBytes{FromBase64Url(Required(jwk, "d"))};
    auto           key = CreatePrivateKey(privateBytes.bytes_, "raw", curve);
    if (CreatePublicKey(key).Export("raw") != publicBytes) {
        throw std::invalid_argument("inconsistent OKP JWK public and private keys");
    }
    return key;
}

/**
 * @brief Exports the required RFC JWK members for the key category.
 * @param key Key to export.
 * @return Key material fields.
 */
Jwk ExportJwk(const KeyObject& key) {
    if (key.Type() == KeyType::SECRET) {
        return {
            {"kty",                                     "oct"},
            {  "k", Base64Url(Detail::KeyAccess::Secret(key))}
        };
    }
    Detail::Begin();
    const auto type       = key.AsymmetricKeyType();
    const bool privateKey = key.Type() == KeyType::PRIVATE;
    auto*      nativeKey  = Detail::KeyAccess::Get(key);
    if (type == "rsa") {
        Jwk result{
            {"kty", "RSA"}
        };
        const auto count = privateKey ? kRsaMembers.size() : 2u;
        for (std::size_t index = 0; index < count; ++index) {
            const auto& [member, parameter] = kRsaMembers[index];
            result.emplace(member, GetNumber(nativeKey, parameter));
        }
        return result;
    }
    if (type == "ec") {
        char group[80];
        Detail::Check(
            EVP_PKEY_get_group_name(nativeKey, group, sizeof(group), nullptr), "get JWK EC group");
        for (const auto& [member, provider] : kCurves) {
            if (std::string_view(provider) != group) {
                continue;
            }
            const auto width = EcCurve(member).second;
            Jwk        result{
                       {"kty", "EC"},
                       {"crv", member},
                       {"x", GetNumber(nativeKey, OSSL_PKEY_PARAM_EC_PUB_X, width)},
                       {"y", GetNumber(nativeKey, OSSL_PKEY_PARAM_EC_PUB_Y, width)}
            };
            if (privateKey) {
                result.emplace("d", GetNumber(nativeKey, OSSL_PKEY_PARAM_PRIV_KEY, width));
            }
            return result;
        }
        throw std::invalid_argument("unsupported JWK EC group");
    }
    const auto* curve = OkpCurve(type);
    Jwk         result{
                {"kty", "OKP"},
                {"crv", curve}
    };
    result.emplace("x", Base64Url(CreatePublicKey(key).Export("raw")));
    if (privateKey) {
        const KeyBytes bytes{key.Export("raw")};
        result.emplace("d", Base64Url(bytes.bytes_));
    }
    return result;
}

}  // namespace XOS::Crypto
