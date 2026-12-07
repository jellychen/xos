/**
 * @file ecdh.cc
 * @brief SEC 1 point handling and ECDH key agreement.
 */

#include "ecdh.h"

#include <stdexcept>

// The classic EC API supports the full SEC 1 point-format surface.
#define OPENSSL_SUPPRESS_DEPRECATED
#include "openssl-support.h"

#include <openssl/ec.h>
#include <openssl/objects.h>

namespace XOS::Crypto {

namespace {

using EcKey   = Detail::Handle<EC_KEY, EC_KEY_free>;
using EcPoint = Detail::Handle<EC_POINT, EC_POINT_free>;

/**
 * @brief Resolves a named EC group using OpenSSL short names and NIST aliases.
 * @param curve Group name.
 * @return OpenSSL curve identifier.
 */
int CurveId(std::string_view curve) {
    const auto name = Detail::Name(curve);
    int        id   = OBJ_sn2nid(name.c_str());
    if (id == NID_undef) {
        id = EC_curve_nist2nid(name.c_str());
    }
    if (id == NID_undef) {
        throw std::invalid_argument("unknown elliptic curve");
    }
    return id;
}

/**
 * @brief Validates an encoded point for the selected curve.
 * @param group Expected EC group.
 * @param bytes Peer public point bytes.
 * @return Owned, non-infinite point on the group.
 */
EcPoint ParsePoint(const EC_GROUP* group, ByteView bytes) {
    EcPoint point(EC_POINT_new(group));
    if (!point) {
        Detail::Fail("allocate EC point");
    }
    if (EC_POINT_oct2point(group, point.get(), Detail::Data(bytes), bytes.size(), nullptr) != 1 ||
        EC_POINT_is_at_infinity(group, point.get()) == 1 ||
        EC_POINT_is_on_curve(group, point.get(), nullptr) != 1) {
        Detail::Fail("invalid EC public point");
    }
    return point;
}

/**
 * @brief Serializes an active EC public point.
 * @param group Selected curve.
 * @param point Public point.
 * @param format SEC 1 point format.
 * @return Encoded public point.
 */
Bytes WritePoint(const EC_GROUP* group, const EC_POINT* point, PointFormat format) {
    if (!point) {
        throw std::logic_error("missing EC public key");
    }
    point_conversion_form_t form;
    switch (format) {
    case PointFormat::COMPRESSED:   form = POINT_CONVERSION_COMPRESSED; break;
    case PointFormat::UNCOMPRESSED: form = POINT_CONVERSION_UNCOMPRESSED; break;
    case PointFormat::HYBRID:       form = POINT_CONVERSION_HYBRID; break;
    default:                        throw std::invalid_argument("unknown EC point format");
    }
    const auto length = EC_POINT_point2oct(group, point, form, nullptr, 0, nullptr);
    if (length == 0) {
        Detail::Fail("size EC public point");
    }
    Bytes output(length);
    if (EC_POINT_point2oct(group, point, form, output.data(), output.size(), nullptr) != length) {
        Detail::Fail("export EC public point");
    }
    return output;
}

}  // namespace

/**
 * @brief Holds a curve with optional key components.
 */
struct ECDH::State {
    EcKey key_;
};

/**
 * @brief Initializes an empty key on the selected curve.
 * @param curve OpenSSL curve name.
 */
ECDH::ECDH(std::string_view curve) : state_(std::make_unique<State>()) {
    Detail::Begin();
    state_->key_.reset(EC_KEY_new_by_curve_name(CurveId(curve)));
    if (!state_->key_) {
        Detail::Fail("initialize ECDH curve");
    }
}

/**
 * @brief Releases key material.
 */
ECDH::~ECDH() = default;

/**
 * @brief Transfers ownership of ECDH state.
 */
ECDH::ECDH(ECDH&&) noexcept = default;

/**
 * @brief Replaces ECDH state.
 * @return This agreement object.
 */
ECDH& ECDH::operator=(ECDH&&) noexcept = default;

/**
 * @brief Rejects use after state has been moved out.
 * @return Owned backend state.
 */
ECDH::State& ECDH::GetState() const {
    if (!state_) {
        throw std::logic_error("ECDH context has been moved");
    }
    return *state_;
}

/**
 * @brief Generates a key and serializes its public point.
 * @param format Requested output point format.
 * @return Encoded public point.
 */
Bytes ECDH::GenerateKeys(PointFormat format) {
    Detail::Begin();
    Detail::Check(EC_KEY_generate_key(GetState().key_.get()), "generate EC key");
    return GetPublicKey(format);
}

/**
 * @brief Decodes a non-infinite peer point and performs ECDH.
 * @param otherPublicKey Peer's encoded public point.
 * @return Fixed-width shared secret.
 */
Bytes ECDH::ComputeSecret(ByteView otherPublicKey) const {
    Detail::Begin();
    const auto* key = GetState().key_.get();
    if (!EC_KEY_get0_private_key(key)) {
        throw std::logic_error("missing EC private key");
    }
    const auto* group = EC_KEY_get0_group(key);
    const auto  peer  = ParsePoint(group, otherPublicKey);
    const auto  bits  = static_cast<std::size_t>(EC_GROUP_get_degree(group));
    Bytes       secret((bits + 7) / 8);
    const int   written = ECDH_compute_key(secret.data(), secret.size(), peer.get(), key, nullptr);
    if (written <= 0) {
        OPENSSL_cleanse(secret.data(), secret.size());
        Detail::Fail("derive ECDH secret");
    }
    secret.resize(static_cast<std::size_t>(written));
    return secret;
}

/**
 * @brief Serializes the current public point.
 * @param format Requested SEC 1 point format.
 * @return Encoded public key.
 */
Bytes ECDH::GetPublicKey(PointFormat format) const {
    Detail::Begin();
    const auto* key = GetState().key_.get();
    return WritePoint(EC_KEY_get0_group(key), EC_KEY_get0_public_key(key), format);
}

/**
 * @brief Exports the current private scalar.
 * @return Big-endian private scalar.
 */
Bytes ECDH::GetPrivateKey() const {
    return Detail::WriteNumber(EC_KEY_get0_private_key(GetState().key_.get()));
}

/**
 * @brief Configures a complete replacement key before publishing it.
 * @param key Big-endian private scalar.
 * @return This agreement object.
 */
ECDH& ECDH::SetPrivateKey(ByteView key) {
    Detail::Begin();
    auto&       state  = GetState();
    const auto* group  = EC_KEY_get0_group(state.key_.get());
    const auto  scalar = Detail::ReadNumber(key);
    if (BN_is_zero(scalar.get()) || BN_cmp(scalar.get(), EC_GROUP_get0_order(group)) >= 0) {
        throw std::invalid_argument("EC private scalar is outside the curve order");
    }
    BN_set_flags(scalar.get(), BN_FLG_CONSTTIME);
    EcKey         replacement(EC_KEY_new());
    const EcPoint point(EC_POINT_new(group));
    if (!replacement || !point) {
        Detail::Fail("allocate EC key");
    }
    Detail::Check(EC_KEY_set_group(replacement.get(), group), "set EC group");
    Detail::Check(
        EC_POINT_mul(group, point.get(), scalar.get(), nullptr, nullptr, nullptr),
        "derive EC public point");
    Detail::Check(EC_KEY_set_private_key(replacement.get(), scalar.get()), "set EC private key");
    Detail::Check(EC_KEY_set_public_key(replacement.get(), point.get()), "set EC public key");
    state.key_ = std::move(replacement);
    return *this;
}

/**
 * @brief Parses and sets a replacement public point.
 * @param key Public point encoded according to SEC 1.
 * @return This agreement object.
 */
ECDH& ECDH::SetPublicKey(ByteView key) {
    Detail::Begin();
    auto*      native = GetState().key_.get();
    const auto point  = ParsePoint(EC_KEY_get0_group(native), key);
    Detail::Check(EC_KEY_set_public_key(native, point.get()), "set EC public key");
    return *this;
}

/**
 * @brief Converts a validated point without generating any key material.
 * @param key Encoded public point.
 * @param curve Curve used to interpret the point.
 * @param format Output format.
 * @return Converted public point.
 */
Bytes ECDH::ConvertKey(ByteView key, std::string_view curve, PointFormat format) {
    ECDH context(curve);
    return context.SetPublicKey(key).GetPublicKey(format);
}

}  // namespace XOS::Crypto
