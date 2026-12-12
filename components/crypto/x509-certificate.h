/**
 * @file x509-certificate.h
 * @brief Parsing and inspection of individual X.509 certificates.
 */

#ifndef XOS_CRYPTO_X509_CERTIFICATE_H
#define XOS_CRYPTO_X509_CERTIFICATE_H

#include "crypto-features.h"

#if XOS_CRYPTO_HAS_BACKEND

#include "certificate-extension.h"
#include "distinguished-name.h"
#include "key-object.h"

#include <chrono>
#include <optional>

namespace XOS::Crypto {

/**
 * @brief Immutable, shareable X.509 certificate parsed from PEM or DER.
 */
class X509Certificate {
public:

    /**
     * @brief Parses a certificate.
     * @param certificate PEM or DER certificate bytes.
     */
    explicit X509Certificate(ByteView certificate);

    /**
     * @brief Formats the subject distinguished name.
     * @return UTF-8 distinguished name, one field per line.
     */
    [[nodiscard]] std::string Subject() const;

    /**
     * @brief Formats the issuer distinguished name.
     * @return UTF-8 distinguished name, one field per line.
     */
    [[nodiscard]] std::string Issuer() const;

    /**
     * @brief Gets the structured subject name, preserving attribute order.
     * @return Decoded name and raw DER.
     */
    [[nodiscard]] DistinguishedName SubjectName() const;

    /**
     * @brief Gets the structured issuer name, preserving attribute order.
     * @return Decoded name and raw DER.
     */
    [[nodiscard]] DistinguishedName IssuerName() const;

    /**
     * @brief Reads every extension, including repeated and unrecognized OIDs.
     * @return Extensions in certificate order.
     */
    [[nodiscard]] std::vector<CertificateExtension> Extensions() const;

    /**
     * @brief Returns the certificate's serial number.
     * @return Uppercase hexadecimal serial number.
     */
    [[nodiscard]] std::string SerialNumber() const;

    /**
     * @brief Encodes the complete certificate.
     * @return DER bytes.
     */
    [[nodiscard]] Bytes Raw() const;

    /**
     * @brief Encodes the signed certificate body.
     * @return DER-encoded TBSCertificate.
     */
    [[nodiscard]] Bytes Tbs() const;

    /**
     * @brief Retrieves the certificate signature.
     * @return Binary signature bytes.
     */
    [[nodiscard]] Bytes Signature() const;

    /**
     * @brief Retrieves the object identifier for the certificate signature algorithm.
     * @return Dotted-decimal object identifier.
     */
    [[nodiscard]] std::string SignatureAlgorithmOid() const;

    /**
     * @brief Looks up the signature algorithm.
     * @return OpenSSL short algorithm name.
     */
    [[nodiscard]] std::string SignatureAlgorithm() const;

    /**
     * @brief Returns the one-based certificate format version.
     * @return Certificate version.
     */
    [[nodiscard]] int Version() const noexcept;

    /**
     * @brief Exports this certificate in PEM format.
     * @return PEM certificate text.
     */
    [[nodiscard]] std::string ToString() const;

    /**
     * @brief Provides the PEM value for serialization.
     * @return PEM certificate text.
     */
    [[nodiscard]] std::string ToJSON() const {
        return ToString();
    }

#if XOS_CRYPTO_HAS_HASH
    /**
     * @brief Gets the SHA-1, SHA-256 or SHA-512 fingerprint.
     * @param digest OpenSSL digest name.
     * @return Uppercase colon-separated fingerprint bytes.
     */
    [[nodiscard]] std::string Fingerprint(std::string_view digest = "sha1") const;

    /**
     * @brief Gets the SHA-256 fingerprint.
     * @return Uppercase colon-separated bytes.
     */
    [[nodiscard]] std::string Fingerprint256() const {
        return Fingerprint("sha256");
    }

    /**
     * @brief Gets the SHA-512 fingerprint.
     * @return Uppercase colon-separated bytes.
     */
    [[nodiscard]] std::string Fingerprint512() const {
        return Fingerprint("sha512");
    }
#endif

    /**
     * @brief Formats the validity start time in GMT.
     * @return The time string, or Bad time value if the ASN.1 value cannot be parsed.
     */
    [[nodiscard]] std::string ValidFrom() const;

    /**
     * @brief Formats the validity end time in GMT.
     * @return The time string, or Bad time value if the ASN.1 value cannot be parsed.
     */
    [[nodiscard]] std::string ValidTo() const;

    /**
     * @brief Gets the certificate's validity start time.
     * @return UTC time with second precision.
     */
    [[nodiscard]] std::chrono::sys_seconds ValidFromDate() const;

    /**
     * @brief Gets the certificate's validity end time.
     * @return UTC time with second precision.
     */
    [[nodiscard]] std::chrono::sys_seconds ValidToDate() const;

    /**
     * @brief Checks certificate authority constraints.
     * @return True if OpenSSL recognizes a CA certificate.
     */
    [[nodiscard]] bool IsCa() const noexcept;

    /**
     * @brief Gets the public key from the certificate.
     * @return Managed public key.
     */
    [[nodiscard]] KeyObject PublicKey() const;

    /**
     * @brief Checks whether an issuer could have issued this certificate.
     * @param issuer Potential issuing certificate.
     * @return True when the issuer names and identifiers match.
     */
    [[nodiscard]] bool CheckIssued(const X509Certificate& issuer) const;

    /**
     * @brief Checks whether the private key matches this certificate.
     * @param key Candidate private key.
     * @return True for a match.
     */
    [[nodiscard]] bool CheckPrivateKey(const KeyObject& key) const;

    /**
     * @brief Verifies the certificate's signature without performing trust validation.
     * @param key Candidate issuer public key.
     * @return True for a valid signature.
     */
    [[nodiscard]] bool Verify(const KeyObject& key) const;

    /**
     * @brief Checks a DNS name against permitted certificate identifiers.
     * @param name DNS hostname to check.
     * @param flags OpenSSL X509_CHECK_FLAG values, or zero for provider defaults.
     * @return The matching certificate identifier when found.
     */
    [[nodiscard]] std::optional<std::string> CheckHost(
        std::string_view name,
        unsigned int     flags = 0) const;

    /**
     * @brief Checks for a matching email identifier.
     * @param email Email address to check.
     * @param flags OpenSSL name check flags.
     * @return True when the address matches.
     */
    [[nodiscard]] bool CheckEmail(std::string_view email, unsigned int flags = 0) const;

    /**
     * @brief Checks an IPv4 or IPv6 address, using the subject alternative name extension.
     * @param address Textual IP address.
     * @return True for an exact address match.
     */
    [[nodiscard]] bool CheckIP(std::string_view address) const;

    /**
     * @brief Lists extended key usage object identifiers.
     * @return Dotted-decimal OIDs, or an empty list if absent.
     */
    [[nodiscard]] std::vector<std::string> KeyUsage() const;

private:

    struct State;
    std::shared_ptr<const State> state_;  // Owned immutable provider certificate.
};

}  // namespace XOS::Crypto

#endif  // XOS_CRYPTO_HAS_BACKEND

#endif
