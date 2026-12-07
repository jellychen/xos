/**
 * @file diffie-hellman.cc
 * @brief Classical DH and the MODP named groups.
 */

#include "diffie-hellman.h"

// The compatibility class exposes independent DH parameter and key-component setters.
#define OPENSSL_SUPPRESS_DEPRECATED
#include "openssl-support.h"

#include <array>
#include <limits>
#include <stdexcept>

#include <openssl/dh.h>

namespace XOS::Crypto {

/**
 * @brief Holds mutable DH keys and immutable parameter verification results.
 */
struct DiffieHellman::State {
    Detail::Handle<DH, DH_free> dh_;
    int                         verify_error_ = 0;
    bool                        named_        = false;

    /**
     * @brief Allocates the provider's classic DH object.
     */
    State() : dh_(DH_new()) {
        if (!dh_) {
            Detail::Fail("allocate Diffie-Hellman context");
        }
    }
};

namespace {

/**
 * @brief Installs a modulus and generator, transferring ownership on success.
 * @param dh Native agreement object.
 * @param prime Owned modulus.
 * @param generator Owned generator.
 */
void SetParameters(DH* dh, Detail::BigNum prime, Detail::BigNum generator) {
    if (!prime || !generator || BN_cmp(generator.get(), BN_value_one()) <= 0 ||
        BN_cmp(generator.get(), prime.get()) >= 0) {
        throw std::invalid_argument("invalid Diffie-Hellman parameters");
    }
    Detail::Check(DH_set0_pqg(dh, prime.get(), nullptr, generator.get()), "set DH parameters");
    static_cast<void>(prime.release());
    static_cast<void>(generator.release());
}

}  // namespace

/**
 * @brief Generates a set of classic DH parameters.
 * @param bits Prime size in bits.
 * @param generator Integer generator.
 */
DiffieHellman::DiffieHellman(int bits, unsigned int generator) : state_(std::make_unique<State>()) {
    if (bits < 512 || generator < 2 ||
        generator > static_cast<unsigned int>(std::numeric_limits<int>::max())) {
        throw std::invalid_argument("invalid Diffie-Hellman prime size or generator");
    }
    Detail::Begin();
    Detail::Check(
        DH_generate_parameters_ex(state_->dh_.get(), bits, static_cast<int>(generator), nullptr),
        "generate DH parameters");
    CheckParameters();
}

/**
 * @brief Imports explicit DH parameter magnitudes.
 * @param prime Big-endian modulus.
 * @param generator Big-endian generator or an empty span for two.
 */
DiffieHellman::DiffieHellman(ByteView prime, ByteView generator)
    : state_(std::make_unique<State>()) {
    Detail::Begin();
    constexpr std::array<std::uint8_t, 1> kDefaultGenerator{2};
    SetParameters(
        state_->dh_.get(),
        Detail::ReadNumber(prime),
        Detail::ReadNumber(generator.empty() ? ByteView(kDefaultGenerator) : generator));
    CheckParameters();
}

/**
 * @brief Selects an RFC 2409 or RFC 3526 standardized group.
 * @param group Node-style MODP group name.
 */
DiffieHellman::DiffieHellman(std::string_view group) : state_(std::make_unique<State>()) {
    const std::pair<std::string_view, BIGNUM* (*)(BIGNUM*)> groups[] = {
        { "modp1",  BN_get_rfc2409_prime_768},
        { "modp2", BN_get_rfc2409_prime_1024},
        { "modp5", BN_get_rfc3526_prime_1536},
        {"modp14", BN_get_rfc3526_prime_2048},
        {"modp15", BN_get_rfc3526_prime_3072},
        {"modp16", BN_get_rfc3526_prime_4096},
        {"modp17", BN_get_rfc3526_prime_6144},
        {"modp18", BN_get_rfc3526_prime_8192},
    };
    const auto lower = [&] {
        std::string result(group);
        for (char& letter : result) {
            if (letter >= 'A' && letter <= 'Z') {
                letter = static_cast<char>(letter - 'A' + 'a');
            }
        }
        return result;
    }();
    Detail::Begin();
    for (const auto& [name, getPrime] : groups) {
        if (lower == name) {
            constexpr std::array<std::uint8_t, 1> kGenerator{2};
            SetParameters(
                state_->dh_.get(),
                Detail::BigNum(getPrime(nullptr)),
                Detail::ReadNumber(kGenerator));
            // These standard primes and their generator are prevalidated.
            state_->named_ = true;
            return;
        }
    }
    throw std::invalid_argument("unknown Diffie-Hellman group");
}

/**
 * @brief Releases keys and parameters.
 */
DiffieHellman::~DiffieHellman() = default;

/**
 * @brief Transfers ownership of agreement state.
 */
DiffieHellman::DiffieHellman(DiffieHellman&&) noexcept = default;

/**
 * @brief Replaces agreement state.
 * @return This agreement object.
 */
DiffieHellman& DiffieHellman::operator=(DiffieHellman&&) noexcept = default;

/**
 * @brief Gets active DH state.
 * @return Mutable backend data.
 */
DiffieHellman::State& DiffieHellman::GetState() const {
    if (!state_) {
        throw std::logic_error("Diffie-Hellman context has been moved");
    }
    return *state_;
}

/**
 * @brief Stores OpenSSL's inspection flags for caller-supplied parameters.
 */
void DiffieHellman::CheckParameters() {
    Detail::Check(DH_check(state_->dh_.get(), &state_->verify_error_), "check DH parameters");
}

/**
 * @brief Generates DH key material and returns the public component.
 * @return Big-endian public key.
 */
Bytes DiffieHellman::GenerateKeys() {
    Detail::Begin();
    Detail::Check(DH_generate_key(GetState().dh_.get()), "generate DH key");
    return GetPublicKey();
}

/**
 * @brief Validates the peer public key before deriving the padded shared secret.
 * @param otherPublicKey Peer's big-endian public key.
 * @return Padded shared secret.
 */
Bytes DiffieHellman::ComputeSecret(ByteView otherPublicKey) const {
    Detail::Begin();
    auto* dh = GetState().dh_.get();
    if (!DH_get0_priv_key(dh)) {
        throw std::logic_error("missing Diffie-Hellman private key");
    }
    const auto peer  = Detail::ReadNumber(otherPublicKey);
    int        flags = 0;
    Detail::Check(DH_check_pub_key(dh, peer.get(), &flags), "check peer DH key");
    if (flags != 0) {
        throw std::invalid_argument("invalid peer Diffie-Hellman public key");
    }
    Bytes     secret(static_cast<std::size_t>(DH_size(dh)));
    const int written = DH_compute_key_padded(secret.data(), peer.get(), dh);
    if (written <= 0) {
        OPENSSL_cleanse(secret.data(), secret.size());
        Detail::Fail("derive DH shared secret");
    }
    secret.resize(static_cast<std::size_t>(written));
    return secret;
}

/**
 * @brief Exports the modulus stored by OpenSSL.
 * @return Unsigned big-endian modulus.
 */
Bytes DiffieHellman::GetPrime() const {
    return Detail::WriteNumber(DH_get0_p(GetState().dh_.get()));
}

/**
 * @brief Exports the generator stored by OpenSSL.
 * @return Unsigned big-endian generator.
 */
Bytes DiffieHellman::GetGenerator() const {
    return Detail::WriteNumber(DH_get0_g(GetState().dh_.get()));
}

/**
 * @brief Exports the current public key.
 * @return Big-endian public key.
 */
Bytes DiffieHellman::GetPublicKey() const {
    return Detail::WriteNumber(DH_get0_pub_key(GetState().dh_.get()));
}

/**
 * @brief Exports the current private key.
 * @return Big-endian private key.
 */
Bytes DiffieHellman::GetPrivateKey() const {
    return Detail::WriteNumber(DH_get0_priv_key(GetState().dh_.get()));
}

/**
 * @brief Replaces public key bytes without replacing the private component.
 * @param key New public key bytes.
 * @return This agreement object.
 */
DiffieHellman& DiffieHellman::SetPublicKey(ByteView key) {
    auto& state = GetState();
    if (state.named_) {
        throw std::logic_error("named DH group keys are generated internally");
    }
    Detail::Begin();
    auto number = Detail::ReadNumber(key);
    Detail::Check(DH_set0_key(state.dh_.get(), number.get(), nullptr), "set DH public key");
    static_cast<void>(number.release());
    return *this;
}

/**
 * @brief Replaces private key bytes without changing the public component.
 * @param key New private key bytes.
 * @return This agreement object.
 */
DiffieHellman& DiffieHellman::SetPrivateKey(ByteView key) {
    auto& state = GetState();
    if (state.named_) {
        throw std::logic_error("named DH group keys are generated internally");
    }
    Detail::Begin();
    auto number = Detail::ReadNumber(key);
    if (BN_is_zero(number.get()) || BN_cmp(number.get(), DH_get0_p(state.dh_.get())) >= 0) {
        throw std::invalid_argument("invalid Diffie-Hellman private key");
    }
    Detail::Check(DH_set0_key(state.dh_.get(), nullptr, number.get()), "set DH private key");
    static_cast<void>(number.release());
    return *this;
}

/**
 * @brief Reports stored parameter validation flags.
 * @return OpenSSL flags.
 */
int DiffieHellman::VerifyError() const {
    return GetState().verify_error_;
}

}  // namespace XOS::Crypto
