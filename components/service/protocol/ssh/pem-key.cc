/**
 * @file pem-key.cc
 * @brief Decodes a strictly bounded SEC1 P-256 SSH host key.
 */

#include "pem-key.h"
#include "../../identity-bytes.h"

#include "../../../../common/functional/scope-exit.h"
#include "../../../../common/strings/base64.h"

namespace XOS::Service::Detail {
namespace {

constexpr std::string_view kPemStart = "-----BEGIN EC PRIVATE KEY-----";
constexpr std::string_view kPemEnd   = "-----END EC PRIVATE KEY-----";

/**
 * @brief Read one DER tag and its minimally encoded definite length.
 * @param bytes Unconsumed DER bytes.
 * @param tag Required single-byte tag.
 * @param value Receives a borrowed DER value.
 * @return True when the complete field was consumed.
 */
bool ReadDer(std::string_view& bytes, unsigned char tag, std::string_view& value) {
    if (bytes.size() < 2 || static_cast<unsigned char>(bytes[0]) != tag) {
        return false;
    }
    std::size_t length = static_cast<unsigned char>(bytes[1]);
    bytes.remove_prefix(2);
    if (length >= 128) {
        const auto octets = length - 128;
        if (octets == 0 || octets > 2 || octets > bytes.size() || bytes[0] == '\0') {
            return false;
        }
        length = 0;
        for (std::size_t index = 0; index < octets; ++index) {
            length = (length << 8) | static_cast<unsigned char>(bytes[index]);
        }
        bytes.remove_prefix(octets);
        if (length < 128) {
            return false;
        }
    }
    if (length > bytes.size()) {
        return false;
    }
    value = bytes.substr(0, length);
    bytes.remove_prefix(length);
    return true;
}

}  // namespace

/**
 * @brief Route PEM identities through the SSH EC key loader.
 * @param identity Requested host credentials.
 * @return True for SEC1 PEM bytes or a PEM identity path.
 */
bool IsPemHostKey(const TlsOptions& identity) {
    if (!identity.windows_thumbprint_.empty()) {
        return false;
    }
    if (!identity.identity_bytes_.empty()) {
        return identity.identity_bytes_.starts_with(kPemStart);
    }
    const auto type = identity.identity_.extension();
    return type == ".pem" || type == ".key";
}

/**
 * @brief Decode the named P-256 curve, private scalar and uncompressed SEC1 point.
 * @param identity Unencrypted SEC1 private key.
 * @param error Receives the setup error.
 * @return Key bytes in X9.63 private-key format.
 */
std::vector<unsigned char> ReadPemHostKey(const TlsOptions& identity, std::error_code& error) {
    if (!identity.password_.empty()) {
        error = std::make_error_code(std::errc::invalid_argument);
        return {};
    }
    std::string       storage;
    std::string       encoded;
    Common::ScopeExit clear([&]() noexcept {
        ClearIdentityBytes(storage.data(), storage.size());
        ClearIdentityBytes(encoded.data(), encoded.size());
    });
    const auto pem = ReadIdentityBytes(identity, 8192, storage, error);
    if (pem.empty()) {
        return {};
    }
    const auto end = pem.find(kPemEnd);
    if (!pem.starts_with(kPemStart) || end == pem.npos || end <= kPemStart.size() ||
        pem.find_first_not_of(" \t\r\n", end + kPemEnd.size()) != pem.npos) {
        error = std::make_error_code(std::errc::invalid_argument);
        return {};
    }
    encoded.reserve(end - kPemStart.size());
    for (const char ch : pem.substr(kPemStart.size(), end - kPemStart.size())) {
        if (ch != '\r' && ch != '\n') {
            encoded.push_back(ch);
        }
    }
    auto decoded = Common::DecodeBase64(encoded, 512);
    if (!decoded) {
        error = std::make_error_code(std::errc::invalid_argument);
        return {};
    }
    auto&             der = decoded.GetValue();
    Common::ScopeExit clearDer([&]() noexcept { ClearIdentityBytes(der.data(), der.size()); });
    std::string_view  input(reinterpret_cast<const char*>(der.data()), der.size());
    std::string_view  sequence;
    std::string_view  version;
    std::string_view  scalar;
    std::string_view  curve;
    std::string_view  publicField;
    // secp256r1 is 1.2.840.10045.3.1.7. Require its named parameters and the public point.
    constexpr std::string_view kCurve = "\x06\x08\x2a\x86\x48\xce\x3d\x03\x01\x07";
    if (!ReadDer(input, 0x30, sequence) || !input.empty() || !ReadDer(sequence, 0x02, version) ||
        version != "\x01" || !ReadDer(sequence, 0x04, scalar) || scalar.size() != 32 ||
        !ReadDer(sequence, 0xa0, curve) || curve != kCurve ||
        !ReadDer(sequence, 0xa1, publicField) || !sequence.empty() ||
        !ReadDer(publicField, 0x03, input) || !publicField.empty() || input.size() != 66 ||
        input[0] != '\0' || input[1] != '\x04') {
        error = std::make_error_code(std::errc::invalid_argument);
        return {};
    }

    input.remove_prefix(1);
    std::vector<unsigned char> key;
    key.reserve(97);
    key.insert(key.end(), input.begin(), input.end());
    key.insert(key.end(), scalar.begin(), scalar.end());
    return key;
}

}  // namespace XOS::Service::Detail
