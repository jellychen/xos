/**
 * @file certificate.cc
 * @brief Verification and extraction of legacy SPKAC.
 */

#include "certificate.h"

#include "openssl-support.h"

#include <openssl/pem.h>

namespace XOS::Crypto {

namespace {

using Spkac = Detail::Handle<NETSCAPE_SPKI, NETSCAPE_SPKI_free>;

/**
 * @brief Decodes raw SPKAC base64 without loading a configuration file.
 * @param input Base64 SPKAC.
 * @return Parsed request, or an empty handle for invalid data.
 */
Spkac Parse(std::string_view input) {
    Detail::Begin();
    if (input.empty()) {
        return {};
    }
    Spkac request(NETSCAPE_SPKI_b64_decode(input.data(), Detail::IntSize(input.size())));
    Detail::Begin();
    return request;
}

}  // namespace

/**
 * @brief Extracts the original challenge octets.
 * @param spkac Base64 SPKAC.
 * @return Challenge bytes.
 */
Bytes Certificate::ExportChallenge(std::string_view spkac) {
    const auto request = Parse(spkac);
    if (!request || !request->spkac || !request->spkac->challenge) {
        return {};
    }
    const auto* challenge = request->spkac->challenge;
    const auto  length    = ASN1_STRING_length(challenge);
    if (length <= 0) {
        return {};
    }
    const auto* data = ASN1_STRING_get0_data(challenge);
    return {data, data + length};
}

/**
 * @brief Encodes the SPKAC public key as SubjectPublicKeyInfo PEM.
 * @param spkac Base64 SPKAC.
 * @return PEM public key bytes.
 */
Bytes Certificate::ExportPublicKey(std::string_view spkac) {
    const auto request = Parse(spkac);
    if (!request) {
        return {};
    }
    const Detail::Key key(NETSCAPE_SPKI_get_pubkey(request.get()));
    if (!key) {
        Detail::Begin();
        return {};
    }
    const Detail::Bio bio(BIO_new(BIO_s_mem()));
    if (!bio) {
        Detail::Fail("allocate SPKAC public key output");
    }
    Detail::Check(PEM_write_bio_PUBKEY(bio.get(), key.get()), "export SPKAC public key");
    return Detail::ReadMemory(bio.get());
}

/**
 * @brief Uses the embedded key to verify the SPKAC signature.
 * @param spkac Base64 SPKAC.
 * @return True for a valid request.
 */
bool Certificate::VerifySpkac(std::string_view spkac) {
    const auto request = Parse(spkac);
    if (!request) {
        return false;
    }
    const Detail::Key key(NETSCAPE_SPKI_get_pubkey(request.get()));
    const bool        valid = key && NETSCAPE_SPKI_verify(request.get(), key.get()) == 1;
    Detail::Begin();
    return valid;
}

}  // namespace XOS::Crypto
