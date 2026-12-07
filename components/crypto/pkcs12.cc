/**
 * @file pkcs12.cc
 * @brief Decoding for PKCS#12 with automatic handling of OpenSSL allocations.
 */

#include "pkcs12.h"

#include "detail/key-access.h"

#include <stdexcept>

#include <openssl/pkcs12.h>

namespace XOS::Crypto {

namespace {

/**
 * @brief Serializes one decoded certificate for the public certificate constructor.
 * @param certificate Decoded native object.
 * @return Managed X.509 certificate.
 */
X509Certificate Import(X509* certificate) {
    const int size = i2d_X509(certificate, nullptr);
    if (size <= 0) {
        Detail::Fail("size PKCS#12 certificate");
    }
    Bytes bytes(static_cast<std::size_t>(size));
    auto* cursor = bytes.data();
    if (i2d_X509(certificate, &cursor) != size) {
        Detail::Fail("encode PKCS#12 certificate");
    }
    return X509Certificate(bytes);
}

/**
 * @brief Frees a stack and every certificate it owns.
 * @param certificates OpenSSL X.509 stack.
 */
void FreeCertificates(STACK_OF(X509) * certificates) {
    sk_X509_pop_free(certificates, X509_free);
}

}  // namespace

/**
 * @brief Verifies and decrypts the PKCS#12 structure with the caller's passphrase.
 * @param bundle DER input.
 * @param passphrase UTF-8 passphrase.
 * @return Keys and certificates found in the bundle.
 */
Pkcs12Bundle ParsePKCS12(ByteView bundle, std::string_view passphrase) {
    if (passphrase.find('\0') != std::string_view::npos) {
        throw std::invalid_argument("PKCS#12 passphrase contains a NUL byte");
    }
    Detail::Begin();
    const auto*                               cursor = Detail::Data(bundle);
    const Detail::Handle<PKCS12, PKCS12_free> container(
        d2i_PKCS12(nullptr, &cursor, Detail::IntSize(bundle.size())));
    if (!container || cursor != Detail::Data(bundle) + bundle.size()) {
        Detail::Fail("decode PKCS#12");
    }
    auto      password            = std::string(passphrase);
    EVP_PKEY* rawKey              = nullptr;
    X509*     rawCertificate      = nullptr;
    STACK_OF(X509)* rawAdditional = nullptr;
    const int result =
        PKCS12_parse(container.get(), password.c_str(), &rawKey, &rawCertificate, &rawAdditional);
    OPENSSL_cleanse(password.data(), password.size());
    Detail::Key                                            key(rawKey);
    const Detail::Handle<X509, X509_free>                  certificate(rawCertificate);
    const Detail::Handle<STACK_OF(X509), FreeCertificates> additional(rawAdditional);
    Detail::Check(result, "parse PKCS#12 contents");

    Pkcs12Bundle output;
    if (key) {
        output.private_key_ = Detail::KeyAccess::Adopt(std::move(key), KeyType::PRIVATE);
    }
    if (certificate) {
        if (output.private_key_) {
            output.certificate_ = Import(certificate.get());
        } else {
            output.additional_.push_back(Import(certificate.get()));
        }
    }
    for (int index = 0; additional && index < sk_X509_num(additional.get()); ++index) {
        output.additional_.push_back(Import(sk_X509_value(additional.get(), index)));
    }
    return output;
}

}  // namespace XOS::Crypto
