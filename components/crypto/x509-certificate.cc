/**
 * @file x509-certificate.cc
 * @brief OpenSSL certificate decoding, presentation and verification.
 */

#include "x509-certificate.h"

#include "key-access.h"
#if XOS_CRYPTO_HAS_HASH
#include "hash.h"
#endif

#include <array>
#include <ctime>

#include <openssl/pem.h>
#include <openssl/x509v3.h>

namespace XOS::Crypto {

/**
 * @brief Owns the decoded certificate.
 */
struct X509Certificate::State {
    Detail::Handle<X509, X509_free> certificate_;
};

namespace {

/**
 * @brief Serializes an X.509 certificate or its signed body to DER.
 * @param certificate Certificate to encode.
 * @tparam EncodeDer OpenSSL DER encoder type.
 * @param encode OpenSSL DER encoder.
 * @return DER bytes.
 */
template <class EncodeDer>
Bytes Encode(auto* certificate, EncodeDer encode) {
    const int length = encode(certificate, nullptr);
    if (length <= 0) {
        Detail::Fail("size X.509 DER");
    }
    Bytes output(static_cast<std::size_t>(length));
    auto* cursor = output.data();
    if (encode(certificate, &cursor) != length) {
        Detail::Fail("encode X.509 DER");
    }
    return output;
}

/**
 * @brief Converts memory BIO output to an owned string.
 * @param bio Memory BIO.
 * @return Text from the BIO.
 */
std::string Text(BIO* bio) {
    const auto bytes = Detail::ReadMemory(bio);
    return {reinterpret_cast<const char*>(Detail::Data(bytes)), bytes.size()};
}

/**
 * @brief Formats a distinguished name using escaped multi-line UTF-8.
 * @param name Distinguished name.
 * @return Formatted name.
 */
std::string NameText(const X509_NAME* name) {
    const Detail::Bio bio(BIO_new(BIO_s_mem()));
    if (!bio || X509_NAME_print_ex(
                    bio.get(),
                    name,
                    0,
                    (XN_FLAG_SEP_MULTILINE | XN_FLAG_FN_SN | ASN1_STRFLGS_ESC_2253 |
                     ASN1_STRFLGS_ESC_CTRL | ASN1_STRFLGS_UTF8_CONVERT)) < 0) {
        Detail::Fail("format X.509 name");
    }
    return Text(bio.get());
}

/**
 * @brief Formats an ASN.1 object identifier without resolving it to an OpenSSL nickname.
 * @param object ASN.1 object to format.
 * @return Dotted decimal OID.
 */
std::string Oid(const ASN1_OBJECT* object) {
    const int length = OBJ_obj2txt(nullptr, 0, object, 1);
    if (length <= 0) {
        Detail::Fail("format X.509 OID");
    }
    std::string output(static_cast<std::size_t>(length) + 1, '\0');
    if (OBJ_obj2txt(output.data(), Detail::IntSize(output.size()), object, 1) != length) {
        Detail::Fail("format X.509 OID");
    }
    output.resize(static_cast<std::size_t>(length));
    return output;
}

/**
 * @brief Copies an ASN.1 string's contents without assuming NUL termination.
 * @param value ASN.1 value.
 * @return Owned bytes.
 */
Bytes Octets(const ASN1_STRING* value) {
    const int size = ASN1_STRING_length(value);
    if (size <= 0) {
        return {};
    }
    const auto* data = ASN1_STRING_get0_data(value);
    return {data, data + size};
}

/**
 * @brief Gets the first encoded ASN.1 sequence from the supplied buffer.
 * @param input Buffer beginning with an ASN.1 sequence.
 * @param contents True to return only the body.
 * @return Borrowed view of the sequence.
 */
ByteView Sequence(ByteView input, bool contents) {
    if (input.empty()) {
        Detail::Fail("decode empty X.509 sequence");
    }
    const auto* cursor   = Detail::Data(input);
    long        length   = 0;
    int         tag      = 0;
    int         tagClass = 0;
    const int   flags =
        ASN1_get_object(&cursor, &length, &tag, &tagClass, Detail::IntSize(input.size()));
    if ((flags & 0x81) != 0 || (flags & V_ASN1_CONSTRUCTED) == 0 || tag != V_ASN1_SEQUENCE ||
        tagClass != V_ASN1_UNIVERSAL || length < 0) {
        Detail::Fail("decode X.509 sequence");
    }
    const auto header = static_cast<std::size_t>(cursor - input.data());
    if (header > input.size() || static_cast<std::size_t>(length) > input.size() - header) {
        Detail::Fail("decode truncated X.509 sequence");
    }
    const auto size = static_cast<std::size_t>(length);
    return contents ? input.subspan(header, size) : input.first(header + size);
}

/**
 * @brief Decodes a distinguished name without losing its DER or multi-valued RDN boundaries.
 * @param name Native X.509 name.
 * @return Structured name with optional UTF-8 attribute values.
 */
DistinguishedName ReadName(const X509_NAME* name) {
    DistinguishedName result{.raw_ = Encode(name, i2d_X509_NAME), .rdns_ = {}};
    int               previousSet = -1;
    const auto        release     = [](unsigned char* value) { OPENSSL_free(value); };
    for (int index = 0; index < X509_NAME_entry_count(name); ++index) {
        auto* entry = X509_NAME_get_entry(name, index);
        if (X509_NAME_ENTRY_set(entry) != previousSet) {
            result.rdns_.emplace_back();
            previousSet = X509_NAME_ENTRY_set(entry);
        }
        unsigned char* data = nullptr;
        const int      size = ASN1_STRING_to_UTF8(&data, X509_NAME_ENTRY_get_data(entry));
        const std::unique_ptr<unsigned char, decltype(release)> text(data, release);
        std::optional<std::string>                              value;
        if (size >= 0) {
            value = size == 0
                        ? std::string{}
                        : std::string(
                              reinterpret_cast<const char*>(data), static_cast<std::size_t>(size));
        } else {
            Detail::Begin();
        }
        result.rdns_.back().emplace_back(Oid(X509_NAME_ENTRY_get_object(entry)), std::move(value));
    }
    return result;
}

/**
 * @brief Renders an ASN.1 time in the OpenSSL GMT display format.
 * @param time ASN.1 time.
 * @return Formatted time or a fixed invalid-time value.
 */
std::string DateText(const ASN1_TIME* time) {
    const Detail::Bio bio(BIO_new(BIO_s_mem()));
    if (!bio) {
        Detail::Fail("allocate X.509 time output");
    }
    if (ASN1_TIME_print(bio.get(), time) != 1) {
        Detail::Begin();
        return "Bad time value";
    }
    return Text(bio.get());
}

/**
 * @brief Converts an ASN.1 time to a time-zone-independent UTC value.
 * @param time ASN.1 time.
 * @return Time point with second precision.
 */
std::chrono::sys_seconds Date(const ASN1_TIME* time) {
    std::tm value{};
    Detail::Check(ASN1_TIME_to_tm(time, &value), "read X.509 validity time");
    using namespace std::chrono;
    const auto day = year(value.tm_year + 1900) / (value.tm_mon + 1) / value.tm_mday;
    return sys_days(day) + hours(value.tm_hour) + minutes(value.tm_min) + seconds(value.tm_sec);
}

}  // namespace

/**
 * @brief Parses PEM or requires a fully consumed DER certificate.
 * @param certificate Input certificate bytes.
 */
X509Certificate::X509Certificate(ByteView certificate) {
    Detail::Begin();
    auto state = std::make_shared<State>();
    auto bio   = Detail::ReadBio(certificate);
    state->certificate_.reset(PEM_read_bio_X509(bio.get(), nullptr, nullptr, nullptr));
    if (!state->certificate_) {
        Detail::Begin();
        const auto* cursor = Detail::Data(certificate);
        state->certificate_.reset(d2i_X509(nullptr, &cursor, Detail::IntSize(certificate.size())));
        if (!state->certificate_ || cursor != Detail::Data(certificate) + certificate.size()) {
            Detail::Fail("parse X.509 certificate");
        }
    }
    state_ = std::move(state);
}

/**
 * @brief Formats the subject name.
 * @return Subject text.
 */
std::string X509Certificate::Subject() const {
    return NameText(X509_get_subject_name(state_->certificate_.get()));
}

/**
 * @brief Formats the issuer name.
 * @return Issuer text.
 */
std::string X509Certificate::Issuer() const {
    return NameText(X509_get_issuer_name(state_->certificate_.get()));
}

/**
 * @brief Extracts the structured subject from the certificate.
 * @return Subject DER and attributes.
 */
DistinguishedName X509Certificate::SubjectName() const {
    return ReadName(X509_get_subject_name(state_->certificate_.get()));
}

/**
 * @brief Extracts the structured issuer from the certificate.
 * @return Issuer DER and attributes.
 */
DistinguishedName X509Certificate::IssuerName() const {
    return ReadName(X509_get_issuer_name(state_->certificate_.get()));
}

/**
 * @brief Copies raw extension values without parsing them by OID.
 * @return Raw ordered extensions.
 */
std::vector<CertificateExtension> X509Certificate::Extensions() const {
    auto*                             certificate = state_->certificate_.get();
    std::vector<CertificateExtension> extensions;
    for (int index = 0; index < X509_get_ext_count(certificate); ++index) {
        auto* extension = X509_get_ext(certificate, index);
        extensions.push_back(
            {Oid(X509_EXTENSION_get_object(extension)),
             X509_EXTENSION_get_critical(extension) != 0,
             Octets(X509_EXTENSION_get_data(extension))});
    }
    return extensions;
}

/**
 * @brief Decodes the serial to an integer and formats it with the provider.
 * @return Hexadecimal serial.
 */
std::string X509Certificate::SerialNumber() const {
    Detail::Begin();
    auto*                serial = X509_get0_serialNumber(state_->certificate_.get());
    const Detail::BigNum number(ASN1_INTEGER_to_BN(serial, nullptr));
    if (!number) {
        Detail::Fail("read X.509 serial number");
    }
    const auto                                     release = [](char* text) { OPENSSL_free(text); };
    const std::unique_ptr<char, decltype(release)> text(BN_bn2hex(number.get()), release);
    if (!text) {
        Detail::Fail("format X.509 serial number");
    }
    return std::string(text.get());
}

/**
 * @brief Serializes the certificate in DER.
 * @return Full certificate bytes.
 */
Bytes X509Certificate::Raw() const {
    Detail::Begin();
    return Encode(state_->certificate_.get(), i2d_X509);
}

/**
 * @brief Copies the certificate body's original encoded sequence.
 * @return TBSCertificate bytes covered by the signature.
 */
Bytes X509Certificate::Tbs() const {
    const auto encoded = Raw();
    const auto tbs     = Sequence(Sequence(encoded, true), false);
    return {tbs.begin(), tbs.end()};
}

/**
 * @brief Copies the signature bit string's binary payload.
 * @return Signature bytes.
 */
Bytes X509Certificate::Signature() const {
    const ASN1_BIT_STRING* signature = nullptr;
    X509_get0_signature(&signature, nullptr, state_->certificate_.get());
    return Octets(signature);
}

/**
 * @brief Retrieves the OID contained in the certificate's signatureAlgorithm field.
 * @return Dotted OID.
 */
std::string X509Certificate::SignatureAlgorithmOid() const {
    const X509_ALGOR*  algorithm = nullptr;
    const ASN1_OBJECT* object    = nullptr;
    X509_get0_signature(nullptr, &algorithm, state_->certificate_.get());
    X509_ALGOR_get0(&object, nullptr, nullptr, algorithm);
    return Oid(object);
}

/**
 * @brief Resolves the signature identifier to a short name where known.
 * @return Algorithm name or OID.
 */
std::string X509Certificate::SignatureAlgorithm() const {
    const auto* name = OBJ_nid2sn(X509_get_signature_nid(state_->certificate_.get()));
    return name ? std::string(name) : SignatureAlgorithmOid();
}

/**
 * @brief Converts the zero-based ASN.1 version to conventional numbering.
 * @return Certificate version.
 */
int X509Certificate::Version() const noexcept {
    return static_cast<int>(X509_get_version(state_->certificate_.get())) + 1;
}

/**
 * @brief Writes the certificate in PEM format.
 * @return PEM text.
 */
std::string X509Certificate::ToString() const {
    Detail::Begin();
    const Detail::Bio bio(BIO_new(BIO_s_mem()));
    if (!bio) {
        Detail::Fail("allocate X.509 PEM output");
    }
    Detail::Check(PEM_write_bio_X509(bio.get(), state_->certificate_.get()), "export X.509 PEM");
    return Text(bio.get());
}

#if XOS_CRYPTO_HAS_HASH
/**
 * @brief Digests the DER certificate and formats an uppercase fingerprint.
 * @param digest Digest name.
 * @return Hexadecimal fingerprint.
 */
std::string X509Certificate::Fingerprint(std::string_view digest) const {
    const auto     bytes  = HashData(digest, Raw());
    constexpr char kHex[] = "0123456789ABCDEF";
    std::string    text;
    for (const auto byte : bytes) {
        if (!text.empty()) {
            text.push_back(':');
        }
        text.push_back(kHex[byte >> 4]);
        text.push_back(kHex[byte & 15]);
    }
    return text;
}
#endif

/**
 * @brief Renders the notBefore field.
 * @return Validity start text.
 */
std::string X509Certificate::ValidFrom() const {
    return DateText(X509_get0_notBefore(state_->certificate_.get()));
}

/**
 * @brief Renders the notAfter field.
 * @return Validity end text.
 */
std::string X509Certificate::ValidTo() const {
    return DateText(X509_get0_notAfter(state_->certificate_.get()));
}

/**
 * @brief Reads the notBefore field.
 * @return UTC start time.
 */
std::chrono::sys_seconds X509Certificate::ValidFromDate() const {
    return Date(X509_get0_notBefore(state_->certificate_.get()));
}

/**
 * @brief Reads the notAfter field.
 * @return UTC end time.
 */
std::chrono::sys_seconds X509Certificate::ValidToDate() const {
    return Date(X509_get0_notAfter(state_->certificate_.get()));
}

/**
 * @brief Uses OpenSSL's basic restrictions check.
 * @return True if the certificate can act as a CA.
 */
bool X509Certificate::IsCa() const noexcept {
    return X509_check_ca(state_->certificate_.get()) > 0;
}

/**
 * @brief Makes an independent reference to the certificate's public key.
 * @return Managed public key.
 */
KeyObject X509Certificate::PublicKey() const {
    Detail::Begin();
    Detail::Key key(X509_get_pubkey(state_->certificate_.get()));
    if (!key) {
        Detail::Fail("get X.509 public key");
    }
    return Detail::KeyAccess::Adopt(std::move(key), KeyType::PUBLIC);
}

/**
 * @brief Checks issuer relationships locally without constructing a trust chain.
 * @param issuer Candidate issuer.
 * @return True if the provider reports a match.
 */
bool X509Certificate::CheckIssued(const X509Certificate& issuer) const {
    return X509_check_issued(issuer.state_->certificate_.get(), state_->certificate_.get()) ==
           X509_V_OK;
}

/**
 * @brief Compares the certificate public key with the private key identity.
 * @param key Candidate private key.
 * @return True for a match.
 */
bool X509Certificate::CheckPrivateKey(const KeyObject& key) const {
    if (key.Type() != KeyType::PRIVATE) {
        return false;
    }
    Detail::Begin();
    const bool matches =
        X509_check_private_key(state_->certificate_.get(), Detail::KeyAccess::Get(key)) == 1;
    Detail::Begin();
    return matches;
}

/**
 * @brief Verifies the signature with caller-supplied key material.
 * @param key Candidate issuer key.
 * @return True for a valid certificate signature.
 */
bool X509Certificate::Verify(const KeyObject& key) const {
    Detail::Begin();
    const bool result = X509_verify(state_->certificate_.get(), Detail::KeyAccess::Get(key)) == 1;
    Detail::Begin();
    return result;
}

/**
 * @brief Checks the certificate's DNS names with OpenSSL's wildcard rules.
 * @param name DNS name to match.
 * @param flags Name matching flags.
 * @return Matching identity if present.
 */
std::optional<std::string> X509Certificate::CheckHost(std::string_view name, unsigned int flags)
    const {
    const auto checked = Detail::Name(name);
    Detail::Begin();
    char*     raw = nullptr;
    const int result =
        X509_check_host(state_->certificate_.get(), checked.data(), checked.size(), flags, &raw);
    const auto                                     release = [](char* text) { OPENSSL_free(text); };
    const std::unique_ptr<char, decltype(release)> match(raw, release);
    if (result < 0) {
        Detail::Fail("check X.509 hostname");
    }
    return result == 1 && match ? std::optional<std::string>(match.get()) : std::nullopt;
}

/**
 * @brief Checks email subject alternative names and the subject according to flags.
 * @param email Email address.
 * @param flags Matching flags.
 * @return True for a match.
 */
bool X509Certificate::CheckEmail(std::string_view email, unsigned int flags) const {
    const auto checked = Detail::Name(email);
    Detail::Begin();
    const int result =
        X509_check_email(state_->certificate_.get(), checked.data(), checked.size(), flags);
    if (result < 0) {
        Detail::Fail("check X.509 email address");
    }
    return result == 1;
}

/**
 * @brief Checks addresses using OpenSSL's IPv4 and IPv6 parser.
 * @param address Textual IP address.
 * @return True for a match.
 */
bool X509Certificate::CheckIP(std::string_view address) const {
    const auto checked = Detail::Name(address);
    return X509_check_ip_asc(state_->certificate_.get(), checked.c_str(), 0) == 1;
}

/**
 * @brief Reads the extended key usage extension as a list of OIDs.
 * @return Object identifiers in certificate order.
 */
std::vector<std::string> X509Certificate::KeyUsage() const {
    Detail::Begin();
    int                                                               status = 0;
    const Detail::Handle<EXTENDED_KEY_USAGE, EXTENDED_KEY_USAGE_free> usage(
        static_cast<EXTENDED_KEY_USAGE*>(
            X509_get_ext_d2i(state_->certificate_.get(), NID_ext_key_usage, &status, nullptr)));
    std::vector<std::string> result;
    if (!usage) {
        if (status != -1) {
            Detail::Fail("read X.509 extended key usage");
        }
        return result;
    }
    for (int index = 0; index < sk_ASN1_OBJECT_num(usage.get()); ++index) {
        result.push_back(Oid(sk_ASN1_OBJECT_value(usage.get(), index)));
    }
    return result;
}

}  // namespace XOS::Crypto
