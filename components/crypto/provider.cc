/**
 * @file provider.cc
 * @brief Native provider discovery and cipher parameter probing.
 */

#include "provider.h"

#if !XOS_CRYPTO_FREESTANDING

#if XOS_CRYPTO_HAS_BACKEND

// ENGINE is available only for builds that retain the OpenSSL 3 compatibility interface.
#define OPENSSL_SUPPRESS_DEPRECATED
#include "openssl-support.h"

#include <algorithm>
#include <array>
#include <exception>
#include <stdexcept>

#include <openssl/ec.h>
#include <openssl/engine.h>
#include <openssl/objects.h>
#include <openssl/provider.h>
#endif

namespace XOS::Crypto {

namespace {

#if XOS_CRYPTO_HAS_CIPHER || XOS_CRYPTO_HAS_HASH || XOS_CRYPTO_HAS_MAC
/**
 * @brief Holds results and defers exceptions until after a C enumeration callback.
 */
struct Enumeration {
    std::vector<std::string> names_;
    std::exception_ptr       error_;
};

/**
 * @brief Normalizes OpenSSL names with platform-independent ASCII casing.
 * @param name Algorithm name.
 * @return Lowercase name.
 */
std::string Lower(std::string_view name) {
    std::string result(name);
    for (char& letter : result) {
        if (letter >= 'A' && letter <= 'Z') {
            letter = static_cast<char>(letter - 'A' + 'a');
        }
    }
    return result;
}

/**
 * @brief Appends a fetched algorithm name, excluding numeric OIDs.
 * @param name Discovered name.
 * @param data Enumeration state.
 */
void Append(const char* name, void* data) noexcept {
    auto& state = *static_cast<Enumeration*>(data);
    if (state.error_ || !name || (*name >= '0' && *name <= '9')) {
        return;
    }
    try {
        state.names_.push_back(Lower(name));
    } catch (...) {
        state.error_ = std::current_exception();
    }
}

/**
 * @brief Collects the names of each provider implementation.
 * @tparam Algorithm Provider algorithm type.
 * @tparam Enumerate EVP enumeration function.
 * @tparam Names EVP algorithm name enumeration function.
 * @tparam Accept Optional predicate selecting algorithms available through this API.
 * @return Sorted distinct names.
 */
template <class Algorithm, auto Enumerate, auto Names, auto Accept = nullptr>
std::vector<std::string> Gather() {
    Enumeration state;
    Enumerate(
        nullptr,
        [](Algorithm* algorithm, void* data) noexcept {
            if constexpr (Accept != nullptr) {
                if (!Accept(algorithm)) {
                    return;
                }
            }
            Names(algorithm, Append, data);
        },
        &state);
    if (state.error_) {
        std::rethrow_exception(state.error_);
    }
    auto& names = state.names_;
    std::sort(names.begin(), names.end());
    names.erase(std::unique(names.begin(), names.end()), names.end());
    return std::move(names);
}
#endif

#if XOS_CRYPTO_HAS_CIPHER
/**
 * @brief Translates OpenSSL cipher mode constants to their names.
 * @param mode OpenSSL mode identifier.
 * @return Lowercase cipher mode name.
 */
std::string_view Mode(int mode) {
    switch (mode) {
    case EVP_CIPH_STREAM_CIPHER: return "stream";
    case EVP_CIPH_ECB_MODE:      return "ecb";
    case EVP_CIPH_CBC_MODE:      return "cbc";
    case EVP_CIPH_CFB_MODE:      return "cfb";
    case EVP_CIPH_OFB_MODE:      return "ofb";
    case EVP_CIPH_CTR_MODE:      return "ctr";
    case EVP_CIPH_GCM_MODE:      return "gcm";
    case EVP_CIPH_CCM_MODE:      return "ccm";
    case EVP_CIPH_XTS_MODE:      return "xts";
    case EVP_CIPH_WRAP_MODE:     return "wrap";
    case EVP_CIPH_OCB_MODE:      return "ocb";
    case EVP_CIPH_SIV_MODE:      return "siv";
    case EVP_CIPH_GCM_SIV_MODE:  return "gcm-siv";
    default:                     return "unknown";
    }
}
#endif

}  // namespace

/**
 * @brief Queries the loaded cipher providers.
 * @return Cipher names and aliases.
 */
std::vector<std::string> GetCiphers() {
#if XOS_CRYPTO_HAS_CIPHER
    return Gather<
        EVP_CIPHER,
        EVP_CIPHER_do_all_provided,
        EVP_CIPHER_names_do_all,
        Detail::IsMessageCipher>();
#else
    return {};
#endif
}

/**
 * @brief Queries the loaded digest providers.
 * @return Digest names and aliases.
 */
std::vector<std::string> GetHashes() {
#if XOS_CRYPTO_HAS_HASH
    return Gather<EVP_MD, EVP_MD_do_all_provided, EVP_MD_names_do_all, Detail::IsMessageDigest>();
#else
    return {};
#endif
}

/**
 * @brief Queries the loaded MAC providers.
 * @return MAC names and aliases.
 */
std::vector<std::string> GetMacs() {
#if XOS_CRYPTO_HAS_MAC
    return Gather<EVP_MAC, EVP_MAC_do_all_provided, EVP_MAC_names_do_all>();
#else
    return {};
#endif
}

/**
 * @brief Gets the available OpenSSL built-in curve identifiers and resolves their names.
 * @return Built-in curve names.
 */
std::vector<std::string> GetCurves() {
#if XOS_CRYPTO_HAS_ECDH
    std::vector<EC_builtin_curve> curves(EC_get_builtin_curves(nullptr, 0));
    const auto                    count = EC_get_builtin_curves(curves.data(), curves.size());
    std::vector<std::string>      result;
    result.reserve(std::min(count, curves.size()));
    for (std::size_t index = 0; index < std::min(count, curves.size()); ++index) {
        if (const auto* name = OBJ_nid2sn(curves[index].nid)) {
            result.emplace_back(name);
        }
    }
    std::sort(result.begin(), result.end());
    return result;
#else
    return {};
#endif
}

/**
 * @brief Fetches a cipher and probes length controls without supplying any key material.
 * @param name OpenSSL name.
 * @param keyLength Optional key length in bytes.
 * @param ivLength Optional IV length in bytes.
 * @return Properties on success.
 */
std::optional<CipherInfo>
GetCipherInfo(std::string_view name, std::optional<int> keyLength, std::optional<int> ivLength) {
#if XOS_CRYPTO_HAS_CIPHER
    Detail::Begin();
    const auto                                        checked = Detail::Name(name);
    const Detail::Handle<EVP_CIPHER, EVP_CIPHER_free> cipher(
        EVP_CIPHER_fetch(nullptr, checked.c_str(), nullptr));
    if (!cipher || !Detail::IsMessageCipher(cipher.get())) {
        Detail::Begin();
        return {};
    }
    const auto mode       = EVP_CIPHER_get_mode(cipher.get());
    const auto nid        = EVP_CIPHER_get_nid(cipher.get());
    const int  defaultKey = EVP_CIPHER_get_key_length(cipher.get());
    const int  defaultIv  = EVP_CIPHER_get_iv_length(cipher.get());
    if ((keyLength && *keyLength != defaultKey) || (ivLength && *ivLength != defaultIv)) {
        const Detail::Handle<EVP_CIPHER_CTX, EVP_CIPHER_CTX_free> context(EVP_CIPHER_CTX_new());
        if (!context) {
            Detail::Fail("allocate cipher probe");
        }
        if (EVP_EncryptInit_ex2(context.get(), cipher.get(), nullptr, nullptr, nullptr) != 1 ||
            (keyLength && EVP_CIPHER_CTX_set_key_length(context.get(), *keyLength) != 1) ||
            (ivLength && *ivLength != defaultIv &&
             EVP_CIPHER_CTX_ctrl(context.get(), EVP_CTRL_AEAD_SET_IVLEN, *ivLength, nullptr) !=
                 1)) {
            Detail::Begin();
            return {};
        }
    }
    const auto* shortName = nid != NID_undef ? OBJ_nid2sn(nid) : nullptr;
    return CipherInfo{
        Lower(shortName ? shortName : EVP_CIPHER_get0_name(cipher.get())),
        std::string(Mode(mode)),
        nid,
        EVP_CIPHER_get_block_size(cipher.get()),
        ivLength.value_or(defaultIv),
        keyLength.value_or(defaultKey)};
#else
    static_cast<void>(name);
    static_cast<void>(keyLength);
    static_cast<void>(ivLength);
    return {};
#endif
}

/**
 * @brief Resolves a numeric cipher NID to a name before fetching its implementation.
 * @param nid Cipher identifier.
 * @param keyLength Proposed key length in bytes.
 * @param ivLength Proposed IV length in bytes.
 * @return Properties when the cipher and lengths are available.
 */
std::optional<CipherInfo>
GetCipherInfo(int nid, std::optional<int> keyLength, std::optional<int> ivLength) {
#if XOS_CRYPTO_HAS_CIPHER
    const auto* name = OBJ_nid2sn(nid);
    return nid <= NID_undef || !name ? std::nullopt : GetCipherInfo(name, keyLength, ivLength);
#else
    static_cast<void>(nid);
    static_cast<void>(keyLength);
    static_cast<void>(ivLength);
    return {};
#endif
}

#if XOS_CRYPTO_HAS_BACKEND

/**
 * @brief Queries OpenSSL's default property selection.
 * @return True when the process default context has enabled FIPS selection.
 */
bool GetFips() noexcept {
    return EVP_default_properties_is_fips_enabled(nullptr) == 1;
}

/**
 * @brief Configures FIPS property selection only when a FIPS provider is available.
 * @param enabled Requested selection.
 */
void SetFips(bool enabled) {
    Detail::Begin();
    if (enabled && OSSL_PROVIDER_available(nullptr, "fips") != 1) {
        throw std::runtime_error("OpenSSL FIPS provider is unavailable");
    }
    Detail::Check(EVP_default_properties_enable_fips(nullptr, enabled), "set OpenSSL FIPS mode");
}

/**
 * @brief Registers the requested legacy engine for specified method classes.
 * @param name Engine identifier.
 * @param flags Method class flags.
 */
void SetEngine(std::string_view name, unsigned int flags) {
    const auto checked = Detail::Name(name);
#if defined(OPENSSL_NO_ENGINE) || defined(OPENSSL_NO_DEPRECATED_3_0)
    static_cast<void>(checked);
    static_cast<void>(flags);
    throw std::runtime_error("this OpenSSL build does not support legacy engines");
#else
    Detail::Begin();
    const Detail::Handle<ENGINE, ENGINE_free> engine(ENGINE_by_id(checked.c_str()));
    if (!engine) {
        Detail::Fail("load OpenSSL engine");
    }
    Detail::Check(ENGINE_set_default(engine.get(), flags), "set default OpenSSL engine");
#endif
}

/**
 * @brief Queries the default library's secure heap occupancy.
 * @return Bytes currently allocated in the secure heap.
 */
std::size_t SecureHeapUsed() noexcept {
    return CRYPTO_secure_used();
}

#endif  // XOS_CRYPTO_HAS_BACKEND

}  // namespace XOS::Crypto

#endif  // !XOS_CRYPTO_FREESTANDING
