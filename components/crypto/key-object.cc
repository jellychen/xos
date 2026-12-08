/**
 * @file key-object.cc
 * @brief OpenSSL public/private key decoding, export and lifetime management.
 */

#include "key-object.h"

#include "key-access.h"
#include "random.h"

#include <algorithm>
#include <array>
#include <stdexcept>

#include <openssl/core_names.h>
#include <openssl/decoder.h>
#include <openssl/encoder.h>
#include <openssl/pem.h>

namespace XOS::Crypto {

/**
 * @brief Owns either symmetric key bytes or an asymmetric provider handle.
 */
struct KeyObject::State {
    KeyType     type_;    // Origin and permitted operations of the stored key.
    Detail::Key key_;     // Provider-managed key for asymmetric keys.
    Bytes       secret_;  // Dedicated symmetric key storage.

    /**
     * @brief Overwrites symmetric key bytes before releasing the allocation.
     */
    ~State() {
        if (!secret_.empty()) {
            OPENSSL_cleanse(secret_.data(), secret_.size());
        }
    }
};

namespace {

/**
 * @brief Maps Node key structures to provider encoder/decoder names.
 * @param type Caller-supplied encoding type.
 * @param privateKey Whether the key contains private material.
 * @return OpenSSL structure name, or null for autodetection.
 */
const char* Structure(std::string_view type, bool privateKey) {
    if (type.empty()) {
        return nullptr;
    }
    if (type == "pkcs8" && privateKey) {
        return "PrivateKeyInfo";
    }
    if (type == "spki" && !privateKey) {
        return "SubjectPublicKeyInfo";
    }
    if (type == "pkcs1" || (type == "sec1" && privateKey)) {
        return "type-specific";
    }
    throw std::invalid_argument("invalid key encoding structure");
}

/**
 * @brief Normalizes a classical key wrapper format.
 * @param format PEM, DER or lowercase equivalents.
 * @return OpenSSL format name.
 */
const char* Encoding(std::string_view format) {
    if (format == "PEM" || format == "pem") {
        return "PEM";
    }
    if (format == "DER" || format == "der") {
        return "DER";
    }
    throw std::invalid_argument("unsupported key encoding format");
}

/**
 * @brief Loads a public or private key selected by the caller.
 * @param bytes Encoded key.
 * @param format Decoder format.
 * @param structure Decoder structure, or null to detect it.
 * @param selection Selection of public or private components.
 * @param passphrase Password bytes for encrypted keys.
 * @return Key on success, or an empty handle on decoding failure.
 */
Detail::Key Decode(
    ByteView    bytes,
    const char* format,
    const char* structure,
    int         selection,
    ByteView    passphrase) {
    EVP_PKEY*                                                     raw = nullptr;
    const Detail::Handle<OSSL_DECODER_CTX, OSSL_DECODER_CTX_free> context(
        OSSL_DECODER_CTX_new_for_pkey(
            &raw, format, structure, nullptr, selection, nullptr, nullptr));
    if (!context) {
        Detail::Fail("allocate key decoder");
    }
    // Set even an empty passphrase so parsing never prompts for terminal input.
    Detail::Check(
        OSSL_DECODER_CTX_set_passphrase(context.get(), Detail::Data(passphrase), passphrase.size()),
        "set key passphrase");
    const auto* data    = Detail::Data(bytes);
    auto        size    = bytes.size();
    const int   decoded = OSSL_DECODER_from_data(context.get(), &data, &size);
    Detail::Key key(raw);
    if (decoded != 1 || (std::string_view(format) == "DER" && size != 0)) {
        return {};
    }
    return key;
}

/**
 * @brief Imports provider-native raw key bytes.
 * @param bytes Raw key material.
 * @param algorithm Name of the raw-key algorithm.
 * @param privateKey Whether to import private material.
 * @return Owned provider key.
 */
Detail::Key DecodeRaw(ByteView bytes, std::string_view algorithm, bool privateKey) {
    const auto  name = Detail::Name(algorithm);
    Detail::Key key(
        privateKey ? EVP_PKEY_new_raw_private_key_ex(
                         nullptr, name.c_str(), nullptr, Detail::Data(bytes), bytes.size())
                   : EVP_PKEY_new_raw_public_key_ex(
                         nullptr, name.c_str(), nullptr, Detail::Data(bytes), bytes.size()));
    if (!key) {
        Detail::Fail("decode raw key");
    }
    return key;
}

/**
 * @brief Exports a provider-native raw public or private key.
 * @param key Provider key.
 * @param privateKey Whether to export private material.
 * @return Raw key bytes.
 */
Bytes EncodeRaw(EVP_PKEY* key, bool privateKey) {
    const auto  get  = privateKey ? EVP_PKEY_get_raw_private_key : EVP_PKEY_get_raw_public_key;
    std::size_t size = 0;
    Detail::Check(get(key, nullptr, &size), "size raw key");
    Bytes bytes(size);
    Detail::Check(get(key, bytes.data(), &size), "export raw key");
    bytes.resize(size);
    return bytes;
}

/**
 * @brief Encodes selected key material with an optional private-key password.
 * @param key Provider key.
 * @param selection Public components or the complete key pair.
 * @param encoded PEM or DER encoding.
 * @param structure OpenSSL encoding structure.
 * @param cipher Optional password-based cipher.
 * @param passphrase Password bytes for encrypted output.
 * @return Owned key material in the selected encoding.
 */
Bytes Encode(
    EVP_PKEY*        key,
    int              selection,
    const char*      encoded,
    const char*      structure,
    std::string_view cipher,
    ByteView         passphrase) {
    const Detail::Handle<OSSL_ENCODER_CTX, OSSL_ENCODER_CTX_free> context(
        OSSL_ENCODER_CTX_new_for_pkey(key, selection, encoded, structure, nullptr));
    const Detail::Bio bio(BIO_new(BIO_s_mem()));
    if (!context || !bio) {
        Detail::Fail("allocate key encoder");
    }
    if (!cipher.empty()) {
        const auto name = Detail::Name(cipher);
        Detail::Check(
            OSSL_ENCODER_CTX_set_cipher(context.get(), name.c_str(), nullptr),
            "configure key encryption");
        Detail::Check(
            OSSL_ENCODER_CTX_set_passphrase(
                context.get(), Detail::Data(passphrase), passphrase.size()),
            "set key passphrase");
    }
    Detail::Check(OSSL_ENCODER_to_bio(context.get(), bio.get()), "encode key");
    return Detail::ReadMemory(bio.get());
}

/**
 * @brief Extracts only the public component, including algorithm parameters.
 * @param key Provider key that may contain private material.
 * @return A fresh provider key constructed from public data.
 */
Detail::Key PublicPart(EVP_PKEY* key) {
    // The decoder may supply both components. Serialize only public data before reuse.
    const auto der    = Encode(key, EVP_PKEY_PUBLIC_KEY, "DER", "SubjectPublicKeyInfo", {}, {});
    auto       result = Decode(der, "DER", "SubjectPublicKeyInfo", EVP_PKEY_PUBLIC_KEY, {});
    if (!result) {
        Detail::Fail("isolate public key");
    }
    return result;
}

}  // namespace

/**
 * @brief Takes ownership of a provider key in a shared state.
 * @param key Owned provider key.
 * @param type Public or private key category.
 * @return Immutable key object.
 */
KeyObject Detail::KeyAccess::Adopt(Detail::Key key, KeyType type) {
    auto state   = std::make_shared<KeyObject::State>();
    state->type_ = type;
    state->key_  = std::move(key);
    return KeyObject(std::move(state));
}

/**
 * @brief Gets the provider key without transferring ownership.
 * @param key Asymmetric key object.
 * @return Borrowed key handle.
 */
EVP_PKEY* Detail::KeyAccess::Get(const KeyObject& key) {
    if (!key.state_ || !key.state_->key_) {
        throw std::invalid_argument("an asymmetric key is required");
    }
    return key.state_->key_.get();
}

/**
 * @brief Borrows bytes directly from an immutable secret key.
 * @param key Symmetric key object.
 * @return Borrowed secret key bytes.
 */
ByteView Detail::KeyAccess::Secret(const KeyObject& key) {
    if (!key.state_ || key.state_->type_ != KeyType::SECRET) {
        throw std::invalid_argument("a secret key is required");
    }
    return key.state_->secret_;
}

/**
 * @brief Moves secret bytes into storage that cleanses on its last release.
 * @param bytes Owned temporary bytes.
 * @return Symmetric key object.
 */
KeyObject Detail::KeyAccess::AdoptSecret(Bytes&& bytes) {
    try {
        auto state     = std::make_shared<KeyObject::State>();
        state->type_   = KeyType::SECRET;
        state->secret_ = std::move(bytes);
        return KeyObject(std::move(state));
    } catch (...) {
        if (!bytes.empty()) {
            OPENSSL_cleanse(bytes.data(), bytes.size());
        }
        throw;
    }
}

/**
 * @brief Shares fully initialized immutable state.
 * @param state Managed key state.
 */
KeyObject::KeyObject(std::shared_ptr<const State> state) noexcept : state_(std::move(state)) {
}

/**
 * @brief Returns the category fixed at construction.
 * @return Key category.
 */
KeyType KeyObject::Type() const noexcept {
    return state_ ? state_->type_ : KeyType::SECRET;
}

/**
 * @brief Translates the provider's canonical algorithm to Node-style spelling.
 * @return Lowercase algorithm name.
 */
std::string KeyObject::AsymmetricKeyType() const {
    if (!state_ || !state_->key_) {
        return {};
    }
    const char* name = EVP_PKEY_get0_type_name(state_->key_.get());
    if (!name) {
        return {};
    }
    std::string result(name);
    for (char& letter : result) {
        if (letter >= 'A' && letter <= 'Z') {
            letter = static_cast<char>(letter - 'A' + 'a');
        }
    }
    return result;
}

/**
 * @brief Reads only parameters associated with the selected asymmetric key family.
 * @return Optional RSA, RSA-PSS, DSA or EC metadata.
 */
std::optional<AsymmetricKeyDetails> KeyObject::GetAsymmetricKeyDetails() const {
    if (Type() == KeyType::SECRET) {
        return {};
    }
    Detail::Begin();
    auto*                key  = Detail::KeyAccess::Get(*this);
    const auto           type = AsymmetricKeyType();
    AsymmetricKeyDetails result;
    if (type == "rsa" || type == "rsa-pss" || type == "dsa") {
        result.modulus_length_ = EVP_PKEY_get_bits(key);
    }
    if (type == "rsa" || type == "rsa-pss") {
        BIGNUM*              raw = nullptr;
        const int            got = EVP_PKEY_get_bn_param(key, OSSL_PKEY_PARAM_RSA_E, &raw);
        const Detail::BigNum exponent(raw);
        Detail::Check(got, "read RSA public exponent");
        result.public_exponent_ = Detail::WriteNumber(exponent.get());
    }
    if (type == "dsa") {
        BIGNUM*              raw = nullptr;
        const int            got = EVP_PKEY_get_bn_param(key, OSSL_PKEY_PARAM_FFC_Q, &raw);
        const Detail::BigNum divisor(raw);
        Detail::Check(got, "read DSA divisor");
        result.divisor_length_ = BN_num_bits(divisor.get());
    }
    if (type == "ec") {
        char name[128];
        Detail::Check(EVP_PKEY_get_group_name(key, name, sizeof(name), nullptr), "read EC group");
        result.named_curve_ = name;
    }
    if (type == "rsa-pss") {
        char name[128];
        int  length = 0;
        if (EVP_PKEY_get_utf8_string_param(
                key, OSSL_PKEY_PARAM_RSA_DIGEST, name, sizeof(name), nullptr) == 1) {
            result.hash_ = name;
        }
        if (EVP_PKEY_get_utf8_string_param(
                key, OSSL_PKEY_PARAM_RSA_MGF1_DIGEST, name, sizeof(name), nullptr) == 1) {
            result.mgf1_hash_ = name;
        }
        if (EVP_PKEY_get_int_param(key, OSSL_PKEY_PARAM_RSA_PSS_SALTLEN, &length) == 1) {
            result.salt_length_ = length;
        }
        Detail::Begin();
    }
    return result;
}

/**
 * @brief Reads the number of stored symmetric key bytes.
 * @return Symmetric size, or zero for an asymmetric or moved-from key.
 */
std::size_t KeyObject::SymmetricKeySize() const noexcept {
    return state_ ? state_->secret_.size() : 0;
}

/**
 * @brief Compares keys without comparing symmetric data in variable time.
 * @param other Other key object.
 * @return Whether the key category and key material match.
 */
bool KeyObject::Equals(const KeyObject& other) const {
    if (!state_ || !other.state_ || Type() != other.Type()) {
        return false;
    }
    if (Type() == KeyType::SECRET) {
        return SymmetricKeySize() == other.SymmetricKeySize() &&
               TimingSafeEqual(state_->secret_, other.state_->secret_);
    }
    Detail::Begin();
    const int equal = EVP_PKEY_eq(state_->key_.get(), other.state_->key_.get());
    Detail::Begin();
    return equal == 1;
}

/**
 * @brief Encodes a key using an explicitly selected format and optional encryption.
 * @param format Requested output format.
 * @param type Requested output structure.
 * @param cipher Private-key password encryption cipher.
 * @param passphrase Key encryption passphrase.
 * @return Owned encoded key.
 */
Bytes KeyObject::Export(
    std::string_view format,
    std::string_view type,
    std::string_view cipher,
    ByteView         passphrase) const {
    if (!state_) {
        throw std::logic_error("key has been moved");
    }
    if (Type() == KeyType::SECRET) {
        if ((!format.empty() && format != "raw" && format != "RAW") || !type.empty() ||
            !cipher.empty() || !passphrase.empty()) {
            throw std::invalid_argument("secret key binary export requires raw format");
        }
        return state_->secret_;
    }
    Detail::Begin();
    auto*      key        = state_->key_.get();
    const bool privateKey = Type() == KeyType::PRIVATE;
    const bool rawPrivate = format == "raw-private";
    const bool rawPublic  = format == "raw-public";
    if (format == "RAW" || format == "raw" || rawPrivate || rawPublic) {
        if (rawPrivate && !privateKey) {
            throw std::invalid_argument("raw-private export requires a private key");
        }
        if (!cipher.empty() || !passphrase.empty() || !type.empty()) {
            throw std::invalid_argument("raw asymmetric keys cannot use encryption or structure");
        }
        return EncodeRaw(key, privateKey && !rawPublic);
    }
    const auto* encoded = Encoding(format);
    if ((!privateKey && !cipher.empty()) || (cipher.empty() && !passphrase.empty())) {
        throw std::invalid_argument("a private key and a cipher are required for key encryption");
    }
    if ((type == "pkcs1" && EVP_PKEY_is_a(key, "RSA") != 1) ||
        (type == "sec1" && EVP_PKEY_is_a(key, "EC") != 1)) {
        throw std::invalid_argument("key type and encoding structure are incompatible");
    }
    const auto* structure =
        Structure(type.empty() ? (privateKey ? "pkcs8" : "spki") : type, privateKey);
    const int selection = privateKey ? EVP_PKEY_KEYPAIR : EVP_PKEY_PUBLIC_KEY;
    return Encode(key, selection, encoded, structure, cipher, passphrase);
}

/**
 * @brief Copies caller key bytes into dedicated managed storage.
 * @param key Borrowed key bytes.
 * @return Symmetric key object.
 */
KeyObject CreateSecretKey(ByteView key) {
    return Detail::KeyAccess::AdoptSecret(key.empty() ? Bytes{} : Bytes(key.begin(), key.end()));
}

/**
 * @brief Imports private key material using a provider decoder.
 * @param key Encoded private key.
 * @param format Input encoding.
 * @param type Input structure or raw key algorithm.
 * @param passphrase Key password bytes.
 * @return Private key object.
 */
KeyObject CreatePrivateKey(
    ByteView         key,
    std::string_view format,
    std::string_view type,
    ByteView         passphrase) {
    Detail::Begin();
    const bool raw = format == "RAW" || format == "raw" || format == "raw-private";
    auto       decoded =
        raw ? DecodeRaw(key, type, true)
                  : Decode(key, Encoding(format), Structure(type, true), EVP_PKEY_KEYPAIR, passphrase);
    if (!decoded) {
        Detail::Fail("decode private key");
    }
    return Detail::KeyAccess::Adopt(std::move(decoded), KeyType::PRIVATE);
}

/**
 * @brief Tries a public key, a private key and finally a certificate.
 * @param key Encoded key or certificate.
 * @param format Input encoding.
 * @param type Input structure or raw key algorithm.
 * @param passphrase Private-key password.
 * @return Public-only key object.
 */
KeyObject
CreatePublicKey(ByteView key, std::string_view format, std::string_view type, ByteView passphrase) {
    Detail::Begin();
    if (format == "RAW" || format == "raw" || format == "raw-public") {
        return Detail::KeyAccess::Adopt(DecodeRaw(key, type, false), KeyType::PUBLIC);
    }
    const auto* encoding = Encoding(format);
    if (type != "pkcs8" && type != "sec1") {
        if (auto decoded =
                Decode(key, encoding, Structure(type, false), EVP_PKEY_PUBLIC_KEY, passphrase)) {
            return Detail::KeyAccess::Adopt(PublicPart(decoded.get()), KeyType::PUBLIC);
        }
    }
    Detail::Begin();
    if (type != "spki") {
        if (auto decoded =
                Decode(key, encoding, Structure(type, true), EVP_PKEY_KEYPAIR, passphrase)) {
            return Detail::KeyAccess::Adopt(PublicPart(decoded.get()), KeyType::PUBLIC);
        }
    }
    if (type.empty()) {
        Detail::Begin();
        Detail::Handle<X509, X509_free> certificate;
        if (std::string_view(encoding) == "PEM") {
            auto bio = Detail::ReadBio(key);
            certificate.reset(PEM_read_bio_X509(bio.get(), nullptr, nullptr, nullptr));
        } else {
            const auto* cursor = Detail::Data(key);
            certificate.reset(d2i_X509(nullptr, &cursor, Detail::IntSize(key.size())));
            // Require the same complete DER consumption as raw key import and X509Certificate.
            if (certificate && cursor != Detail::Data(key) + key.size()) {
                throw std::invalid_argument("unexpected data after DER certificate");
            }
        }
        if (certificate) {
            Detail::Key publicKey(X509_get_pubkey(certificate.get()));
            if (publicKey) {
                return Detail::KeyAccess::Adopt(std::move(publicKey), KeyType::PUBLIC);
            }
        }
    }
    Detail::Fail("decode public key");
}

/**
 * @brief Reimports only the public representation of a private key.
 * @param key Asymmetric key object.
 * @return Public-only key object.
 */
KeyObject CreatePublicKey(const KeyObject& key) {
    auto* native = Detail::KeyAccess::Get(key);
    if (key.Type() == KeyType::PUBLIC) {
        return key;
    }
    Detail::Begin();
    return Detail::KeyAccess::Adopt(PublicPart(native), KeyType::PUBLIC);
}

/**
 * @brief Generates a symmetric key using the same DRBG as random byte generation.
 * @param type aes or hmac.
 * @param bits Key length in bits.
 * @return Managed symmetric key.
 */
KeyObject GenerateKeySync(std::string_view type, std::size_t bits) {
    if ((type == "aes" && bits != 128 && bits != 192 && bits != 256) ||
        (type == "hmac" && (bits < 8 || bits > 0x7fffffffu)) || (type != "aes" && type != "hmac")) {
        throw std::invalid_argument("invalid symmetric key type or length");
    }
    return Detail::KeyAccess::AdoptSecret(RandomBytes(bits / 8));
}

}  // namespace XOS::Crypto
