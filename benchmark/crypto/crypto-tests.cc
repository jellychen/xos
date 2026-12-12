/**
 * @file crypto-tests.cc
 * @brief Native crypto regression tests and Node.js 26.4.0 reference vectors.
 */

#include <crypto/crypto.h>

#include <algorithm>
#include <array>
#include <functional>
#include <iostream>
#include <stdexcept>

namespace {

using namespace XOS::Crypto;

/**
 * @brief Fails the test with an actionable operation name.
 * @param condition Expected condition.
 * @param operation Description of the failing check.
 */
void Require(bool condition, std::string_view operation) {
    if (!condition) {
        throw std::runtime_error(std::string(operation));
    }
}

#if XOS_CRYPTO_HAS_HASH || XOS_CRYPTO_HAS_MAC || XOS_CRYPTO_HAS_PBKDF2 || XOS_CRYPTO_HAS_HKDF || \
    XOS_CRYPTO_HAS_SCRYPT || XOS_CRYPTO_HAS_ARGON2 || XOS_CRYPTO_HAS_CIPHER
/**
 * @brief Encodes bytes for comparison against reference vectors.
 * @param bytes Cryptographic output.
 * @return Lowercase hexadecimal representation.
 */
std::string Hex(ByteView bytes) {
    constexpr char kDigits[] = "0123456789abcdef";
    std::string    result;
    result.reserve(2 * bytes.size());
    for (const auto byte : bytes) {
        result.push_back(kDigits[byte >> 4]);
        result.push_back(kDigits[byte & 15]);
    }
    return result;
}
#endif

/**
 * @brief Asserts rejection of invalid cryptographic input.
 * @param operation Callback that must fail.
 * @param message Failure message if the input is accepted.
 */
template <class Operation>
void Reject(Operation operation, std::string_view message) {
    try {
        operation();
    } catch (const std::exception&) {
        return;
    }
    throw std::runtime_error(std::string(message));
}

/**
 * @brief Checks digest, MAC and password derivation against reference vectors.
 */
void DigestsAndKdfs() {
#if XOS_CRYPTO_HAS_HASH
    const auto input = AsBytes("abc");
    Require(
        Hex(HashData("sha3-256", input)) ==
            "3a985da74fe225b2045c172d6bd390bd855f086e3e9d525b46bfe24511431532",
        "SHA3");
    Require(
        Hex(HashData("shake128", input, 20)) == "5881092dd818bf5cf8a3ddb793fbcba74097d5c5",
        "SHAKE XOF length");
    Hash shake("shake128", 20);
    Require(shake.Copy().Digest().size() == 16, "SHAKE copy default length");
    Require(HashData("RSA-SHA256", input) == HashData("sha256", input), "digest alias");
    const auto                   expected = HashData("sha256", input);
    std::array<std::uint8_t, 40> buffer;
    buffer.fill(0xa5);
    Require(
        HashDataInto("RSA-SHA256", input, buffer) == expected.size() &&
            std::ranges::equal(expected, std::span(buffer).first(expected.size())) &&
            buffer.back() == 0xa5,
        "one-shot digest into caller buffer");
    Require(
        HashDataInto("shake128", input, buffer, 20) == 20 &&
            Hex(std::span(buffer).first(20)) == "5881092dd818bf5cf8a3ddb793fbcba74097d5c5",
        "XOF digest into caller buffer");
    Require(HashDataInto("shake128", input, {}, 0) == 0, "empty XOF output");
    Hash incremental("sha256");
    incremental.Update(input);
    const auto small  = std::span(buffer).first(incremental.DigestSize() - 1);
    const auto before = buffer;
    Reject([&] { incremental.ResetAndDigestInto({}, small); }, "short reusable digest destination");
    Reject([&] { incremental.DigestInto(small); }, "short digest destination");
    Reject([&] { HashDataInto("sha256", input, small); }, "short one-shot destination");
    Require(buffer == before, "short destinations are untouched");
    Require(
        incremental.DigestInto(buffer) == expected.size() &&
            std::ranges::equal(expected, std::span(buffer).first(expected.size())) &&
            buffer.back() == 0xa5,
        "incremental digest can be retried after a short buffer");
    Reject([&] { incremental.DigestInto(buffer); }, "finalized digest into buffer");
    Hash original("sha256");
    original.Update(AsBytes("ab"));
    auto copy = original.Copy();
    Require(original.Update(AsBytes("c")).Digest() == HashData("sha256", input), "hash update");
    Require(copy.Update(AsBytes("d")).Digest() == HashData("sha256", AsBytes("abd")), "hash copy");
    Reject([&] { static_cast<void>(original.Digest()); }, "finalized digest");
#endif

#if XOS_CRYPTO_HAS_MAC
    Require(
        Hex(Hmac("sha256", AsBytes("key")).Update(AsBytes("abc")).Digest()) ==
            "9c196e32dc0175f86f4b1cb89289d6619de6bee699e4c378e68309ed97a1a6ab",
        "HMAC");
#endif

#if XOS_CRYPTO_HAS_PBKDF2
    Require(
        Hex(Pbkdf2Sync(AsBytes("password"), AsBytes("salt"), 2, 32, "sha256")) ==
            "ae4d0c95af6b46d32d0adff928f06dd02a303f8ef3c251dfd6e2d85a95474c43",
        "PBKDF2");
#endif

#if XOS_CRYPTO_HAS_HKDF
    Require(
        Hex(HkdfSync("sha256", AsBytes("secret"), AsBytes("salt"), AsBytes("context"), 32)) ==
            "61a4f201a867bcc12381ddb180d27074408d03ee9d5750855e5a12d967fa060f",
        "HKDF");
#endif

#if XOS_CRYPTO_HAS_SCRYPT
    Require(
        Hex(ScryptSync({}, {}, 64, {16, 1, 1})) ==
            "77d6576238657b203b19ca42c18a0497f16b4844e3074ae8dfdffa3fede21442fc"
            "d0069ded0948f8326a753a0fc81f17e8d3e0fb2e0d3628cf35e20c38d18906",
        "scrypt");
#endif

#if XOS_CRYPTO_HAS_ARGON2
    Argon2Parameters argon{
        .message_         = AsBytes("pass"),
        .nonce_           = AsBytes("12345678"),
        .parallelism_     = 2,
        .tag_length_      = 32,
        .memory_          = 32,
        .passes_          = 2,
        .secret_          = {},
        .associated_data_ = {},
    };
    Require(
        Hex(Argon2Sync("argon2d", argon)) ==
            "da03775d319d8488acbc2a0cd8a7e281c736bcfa329dc10d41d297a9fb4bce47",
        "Argon2d");
    Require(
        Hex(Argon2Sync("argon2i", argon)) ==
            "d6e412482bea7e8420ed1090abc3aef7b537136a476c77ec0a4780d4de2f4560",
        "Argon2i");
    Require(
        Hex(Argon2Sync("argon2id", argon)) ==
            "08ee8cd9f4744656fc8fe4bb55a356378507ceb318d7aed9df586248c9d9a1c4",
        "Argon2id");
    argon.secret_          = AsBytes("secret");
    argon.associated_data_ = AsBytes("context");
    // Node.js 26.4.0 reference tags include both secret and associated data.
    constexpr std::pair<std::string_view, std::string_view> kArgonVectors[] = {
        { "argon2d", "40fdadfd9f3dd41500171b2d06ee43cbf5296120e1f5205699faeae5a36a1722"},
        { "argon2i", "10e7857e3f5e0a1e566ace24d61a37d69ac497c851d4fdb70b4495f55ddb7f23"},
        {"argon2id", "bf19a767fbc790e368f93a3307ac7319f2a037530b57988eaadcfcb52d1f4655"},
    };
    for (const auto& [name, expected] : kArgonVectors) {
        Require(Hex(Argon2Sync(name, argon)) == expected, name);
    }
    argon.memory_ = 15;
    Reject(
        [&] { static_cast<void>(Argon2Sync("argon2id", argon)); },
        "Argon2 memory smaller than eight KiB per lane");

#endif
}

#if XOS_CRYPTO_HAS_CIPHER
/**
 * @brief Checks AEAD ciphertext, tags, and authentication failures.
 * @param algorithm OpenSSL AEAD cipher name.
 * @param tagLength Expected tag length.
 * @param encrypted Expected ciphertext in hexadecimal.
 * @param expectedTag Expected tag in hexadecimal.
 */
void Aead(
    std::string_view algorithm,
    std::size_t      tagLength,
    std::string_view encrypted,
    std::string_view expectedTag) {
    const Bytes key(16);
    const Bytes iv(12);
    const auto  plain = AsBytes("hello world");
    const auto  aad   = AsBytes("aad");
    Cipheriv    cipher(algorithm, key, iv, tagLength);
    cipher.SetAAD(aad, plain.size());
    const auto capacity = cipher.UpdateBufferSize(plain.size());
    Bytes      ciphertext(capacity + 1, 0xa5);
    Reject(
        [&] {
            static_cast<void>(cipher.UpdateInto(plain, std::span(ciphertext).first(capacity - 1)));
        },
        "short cipher buffer");
    Reject(
        [&] {
            static_cast<void>(
                cipher.UpdateInto(ByteView(ciphertext).first(plain.size()), ciphertext));
        },
        "overlapping cipher buffers");
    Require(
        std::ranges::all_of(ciphertext, [](auto byte) { return byte == 0xa5; }),
        "rejected updates preserve caller buffer");
    const auto written = cipher.UpdateInto(plain, ciphertext);
    Require(ciphertext.back() == 0xa5, "cipher update respects the output boundary");
    ciphertext.resize(written);
    const auto tail = cipher.Final();
    ciphertext.insert(ciphertext.end(), tail.begin(), tail.end());
    auto tag = cipher.GetAuthTag();
    Require(
        Hex(ciphertext) == encrypted, std::string(algorithm) + " ciphertext: " + Hex(ciphertext));
    Require(Hex(tag) == expectedTag, std::string(algorithm) + " tag: " + Hex(tag));

    Decipheriv decipher(algorithm, key, iv, tagLength);
    decipher.SetAuthTag(tag).SetAAD(aad, plain.size());
    Bytes result(decipher.UpdateBufferSize(ciphertext.size()));
    result.resize(decipher.UpdateInto(ciphertext, result));
    const auto final = decipher.Final();
    result.insert(result.end(), final.begin(), final.end());
    Require(result == Bytes(plain.begin(), plain.end()), "AEAD round trip");

    const auto sealed = EncryptAead(algorithm, key, iv, plain, aad, tagLength);
    Require(sealed.ciphertext_ == ciphertext && sealed.tag_ == tag, "one-shot AEAD vector");
    Require(
        DecryptAead(algorithm, key, iv, sealed.ciphertext_, sealed.tag_, aad, tagLength) == result,
        "verified one-shot decryption");
    Reject(
        [&] {
            static_cast<void>(
                DecryptAead(algorithm, key, iv, ciphertext, tag, AsBytes("different"), tagLength));
        },
        "modified AEAD associated data");
    auto modified = ciphertext;
    modified.front() ^= 1;
    Reject(
        [&] { static_cast<void>(DecryptAead(algorithm, key, iv, modified, tag, aad, tagLength)); },
        "modified AEAD ciphertext");

    const auto empty = EncryptAead(algorithm, key, iv, {}, aad, tagLength);
    Require(
        empty.ciphertext_.empty() &&
            DecryptAead(algorithm, key, iv, {}, empty.tag_, aad, tagLength).empty(),
        "empty AEAD message");
    auto emptyTag = empty.tag_;
    emptyTag.front() ^= 1;
    Reject(
        [&] { static_cast<void>(DecryptAead(algorithm, key, iv, {}, emptyTag, aad, tagLength)); },
        "modified AEAD tag on empty message");
    tag.front() ^= 1;
    Decipheriv invalid(algorithm, key, iv, tagLength);
    invalid.SetAuthTag(tag).SetAAD(aad, plain.size());
    Reject(
        [&] {
            static_cast<void>(invalid.Update(ciphertext));
            static_cast<void>(invalid.Final());
        },
        "modified AEAD tag");
    Reject(
        [&] {
            static_cast<void>(DecryptAead(algorithm, key, iv, ciphertext, tag, aad, tagLength));
        },
        "one-shot AEAD rejects a modified tag");
    Reject(
        [&] {
            static_cast<void>(DecryptAead(
                algorithm,
                key,
                iv,
                ciphertext,
                ByteView(sealed.tag_).first(tagLength - 1),
                aad,
                tagLength));
        },
        "one-shot AEAD rejects a truncated tag");
}
#endif

/**
 * @brief Verifies basic key encodings, signatures and key agreement.
 */
void Keys() {
    const auto data = AsBytes("abc");
    const auto ed   = GenerateKeyPairSync("ed25519");
#if XOS_CRYPTO_HAS_SIGNATURE
    const auto signature = SignData({}, data, ed.private_key_);
    Require(VerifyData({}, data, ed.public_key_, signature), "Ed25519 signature");
    Require(!VerifyData({}, AsBytes("abd"), ed.public_key_, signature), "Ed25519 changed message");
#endif

    Require(
        CreatePrivateKey(ed.private_key_.Export("PEM", "pkcs8")).Equals(ed.private_key_),
        "PEM private key");
    Require(
        CreatePublicKey(ed.public_key_.Export("DER", "spki"), "DER", "spki").Equals(ed.public_key_),
        "DER public key");
    Require(
        CreatePrivateKey(ed.private_key_.Export("RAW"), "RAW", "ed25519").Equals(ed.private_key_),
        "raw Ed25519");
    const auto publicBytes = ed.private_key_.Export("raw-public");
    Require(
        publicBytes == ed.public_key_.Export("raw") &&
            CreatePublicKey(publicBytes, "raw-public", "ed25519").Equals(ed.public_key_),
        "explicit raw public key");
    Require(
        CreatePrivateKey(ed.private_key_.Export("raw-private"), "raw-private", "ed25519")
            .Equals(ed.private_key_),
        "explicit raw private key");
    Reject([&] { static_cast<void>(ed.public_key_.Export("raw-private")); }, "private export");
    const auto publicFromPrivate = CreatePublicKey(ed.private_key_.Export("PEM", "pkcs8"));
    Require(
        publicFromPrivate.Type() == KeyType::PUBLIC && publicFromPrivate.Equals(ed.public_key_),
        "public-only import from a private key");
    const auto unrelated    = GenerateKeyPairSync("ed25519");
    auto       inconsistent = ExportJwk(ed.private_key_);
    inconsistent.at("x")    = ExportJwk(unrelated.public_key_).at("x");
    Reject([&] { static_cast<void>(ImportJwk(inconsistent)); }, "inconsistent OKP JWK");
    Require(ImportJwk(ExportJwk(ed.private_key_)).Equals(ed.private_key_), "OKP JWK");
    Require(ImportJwk(ExportJwk(CreateSecretKey(data))).Equals(CreateSecretKey(data)), "oct JWK");
    const auto passphrase = AsBytes("test-pass");
    const auto encrypted  = ed.private_key_.Export("PEM", "pkcs8", "aes-256-cbc", passphrase);
    Require(
        CreatePrivateKey(encrypted, "PEM", "pkcs8", passphrase).Equals(ed.private_key_),
        "encrypted PKCS#8");
    Reject([&] { static_cast<void>(CreatePrivateKey(encrypted)); }, "wrong key password");

    KeyGenOptions ecOptions;
    ecOptions.named_curve_ = "prime256v1";
    const auto ec          = GenerateKeyPairSync("ec", ecOptions);
    Require(ImportJwk(ExportJwk(ec.private_key_)).Equals(ec.private_key_), "EC JWK");
#if XOS_CRYPTO_HAS_SIGNATURE
    SignatureOptions p1363;
    p1363.ieee_p1363_ = true;
#if XOS_CRYPTO_HAS_HASH
    Sign       signer("sha256");
    const auto ecSignature = signer.Update(data).Final(ec.private_key_, p1363);
    Require(ecSignature.size() == 64, "P1363 size");
    Verify verifier("sha256");
    Require(verifier.Update(data).Final(ec.public_key_, ecSignature, p1363), "streaming ECDSA");
#else
    const auto ecSignature = SignData("sha256", data, ec.private_key_, p1363);
#endif
    Require(VerifyData("sha256", data, ec.public_key_, ecSignature, p1363), "one-shot ECDSA");
#endif

    KeyGenOptions rsaOptions;
    rsaOptions.modulus_length_ = 2048;
    const auto rsa             = GenerateKeyPairSync("rsa", rsaOptions);
    Require(ImportJwk(ExportJwk(rsa.private_key_)).Equals(rsa.private_key_), "RSA JWK");
#if XOS_CRYPTO_HAS_RSA_CIPHER
    const auto encryptedMessage = PublicEncrypt(rsa.public_key_, data);
    Require(
        PrivateDecrypt(rsa.private_key_, encryptedMessage) == Bytes(data.begin(), data.end()),
        "RSA OAEP round trip");
    const auto transformed = PrivateEncrypt(rsa.private_key_, data);
    Require(
        PublicDecrypt(rsa.public_key_, transformed) == Bytes(data.begin(), data.end()),
        "RSA private transform");
#endif

#if XOS_CRYPTO_HAS_KEY_AGREEMENT
    const auto alice = GenerateKeyPairSync("x25519");
    const auto bob   = GenerateKeyPairSync("x25519");
    Require(
        TimingSafeEqual(
            DeriveSharedSecret(alice.private_key_, bob.public_key_),
            DeriveSharedSecret(bob.private_key_, alice.public_key_)),
        "X25519");
#endif

#if XOS_CRYPTO_HAS_KEM
    const auto kem           = GenerateKeyPairSync("ml-kem-768");
    const auto encapsulation = Encapsulate(kem.public_key_);
    Require(
        TimingSafeEqual(
            Decapsulate(kem.private_key_, encapsulation.ciphertext_), encapsulation.shared_key_),
        "ML-KEM");
#endif
}

/**
 * @brief Checks certificate parsing, matching, signature verification and DER export.
 */
void Certificates() {
    // Self-signed fixture with DNS, email and IP identifiers. The test does not check trust.
    constexpr std::string_view kPem = R"(-----BEGIN CERTIFICATE-----
MIIBkjCCAUSgAwIBAgIBSDAFBgMrZXAwIzEhMB8GA1UEAwwYY3J5cHRvLXRlc3Qu
ZXhhbXBsZS50ZXN0MB4XDTI2MTIwNzA2MzIwOFoXDTI2MTIxNDA2MzIwOFowIzEh
MB8GA1UEAwwYY3J5cHRvLXRlc3QuZXhhbXBsZS50ZXN0MCowBQYDK2VwAyEAIo1F
Hdik42XkPdcB21gK4iLpCTweay1zfw9IohiIAW6jgZwwgZkwHQYDVR0OBBYEFN9g
tIzxuIlNAQnfrfcj+ddTSjVcMB8GA1UdIwQYMBaAFN9gtIzxuIlNAQnfrfcj+ddT
SjVcMA8GA1UdEwEB/wQFMAMBAf8wMQYDVR0RBCowKIIMZXhhbXBsZS50ZXN0gRJh
ZG1pbkBleGFtcGxlLnRlc3SHBH8AAAEwEwYDVR0lBAwwCgYIKwYBBQUHAwEwBQYD
K2VwA0EA2Ql3rPanD7CQs67rnYZAxAuRVqRu1lumH1VTh5NM8PVkFUl6GhJXtULY
8e+yLIUlQdun0f5PFu9Zo1ZQU+PaCg==
-----END CERTIFICATE-----
)";
    const X509Certificate      certificate(AsBytes(kPem));
    auto                       certificateDer = certificate.Raw();
    Require(
        CreatePublicKey(certificateDer, "DER").Equals(certificate.PublicKey()),
        "public key from a DER certificate");
    certificateDer.push_back(0);
    Reject(
        [&] { static_cast<void>(CreatePublicKey(certificateDer, "DER")); },
        "trailing data after DER certificate");
    Require(certificate.Version() == 3 && certificate.SerialNumber() == "48", "X.509 metadata");
    Require(
        certificate.Subject() == certificate.Issuer() && certificate.CheckIssued(certificate),
        "X.509 subject and issuer");
    const auto subject = certificate.SubjectName();
    Require(
        subject.rdns_.size() == 1 && !subject.raw_.empty() &&
            subject.rdns_.front().front().first == "2.5.4.3" &&
            subject.rdns_.front().front().second == "crypto-test.example.test",
        "structured X.509 name");
    Require(
        certificate.Extensions().size() >= 4 && certificate.ValidFrom().ends_with(" GMT"),
        "X.509 extensions and validity");
#if XOS_CRYPTO_HAS_HASH
    Require(certificate.Fingerprint256().size() == 95, "X.509 fingerprint");
#endif
    Require(
        certificate.CheckHost("example.test") == "example.test" &&
            certificate.CheckEmail("admin@example.test") && certificate.CheckIP("127.0.0.1"),
        "X.509 subject alternative names");
    Require(
        certificate.Verify(certificate.PublicKey()) &&
            certificate.SignatureAlgorithmOid() == "1.3.101.112",
        "X.509 Ed25519 signature");
    Require(
        certificate.Raw() == X509Certificate(certificate.Raw()).Raw() &&
            certificate.ToString() == kPem && !certificate.Tbs().empty(),
        "X.509 encoding");
    Require(
        certificate.KeyUsage() == std::vector<std::string>{"1.3.6.1.5.5.7.3.1"} &&
            certificate.ValidToDate() > certificate.ValidFromDate(),
        "X.509 fields");
    Require(
        !Certificate::VerifySpkac("invalid") && Certificate::ExportChallenge("invalid").empty(),
        "invalid SPKAC");
    Reject([] { static_cast<void>(ParsePKCS12(AsBytes("invalid"))); }, "invalid PKCS#12");
}

/**
 * @brief Checks stateful Diffie-Hellman interoperability.
 */
void Agreement() {
#if XOS_CRYPTO_HAS_DIFFIE_HELLMAN
    auto       alice       = CreateDiffieHellmanGroup("modp14");
    auto       bob         = GetDiffieHellman("MODP14");
    const auto publicAlice = alice.GenerateKeys();
    const auto publicBob   = bob.GenerateKeys();
    const auto secretAlice = alice.ComputeSecret(publicBob);
    Require(
        secretAlice.size() == 256 && TimingSafeEqual(secretAlice, bob.ComputeSecret(publicAlice)),
        "MODP key agreement");
    Reject([&] { static_cast<void>(alice.ComputeSecret(Bytes{1})); }, "invalid DH peer key");
#endif

#if XOS_CRYPTO_HAS_ECDH
    ECDH       ecAlice("prime256v1");
    ECDH       ecBob("P-256");
    const auto pointAlice = ecAlice.GenerateKeys(PointFormat::COMPRESSED);
    const auto pointBob   = ecBob.GenerateKeys();
    Require(
        ECDH::ConvertKey(pointAlice, "prime256v1") == ecAlice.GetPublicKey(),
        "EC point conversion");
    Require(
        TimingSafeEqual(ecAlice.ComputeSecret(pointBob), ecBob.ComputeSecret(pointAlice)),
        "EC key agreement");
    ECDH copy("prime256v1");
    copy.SetPrivateKey(ecAlice.GetPrivateKey());
    Require(copy.GetPublicKey() == ecAlice.GetPublicKey(), "EC private key import");
    Reject([&] { static_cast<void>(copy.ComputeSecret(Bytes{0})); }, "invalid EC peer key");
#endif
}

/**
 * @brief Checks discovery results and scheduling without a runtime pool dependency.
 */
void Runtime() {
    static_assert(XOS_CRYPTO_HAS_BACKEND);
    Require(IsCurrentSystemSupported() == XOS::SystemSupport::SUPPORTED, "native backend");
    const auto ciphers = GetCiphers();
    const auto hashes  = GetHashes();
#if XOS_CRYPTO_HAS_CIPHER
    Require(std::ranges::find(ciphers, "aes-128-gcm") != ciphers.end(), "cipher discovery");
    const auto gcm = GetCipherInfo("aes-128-gcm");
    Require(gcm && gcm->mode_ == "gcm" && gcm->iv_length_ == 12, "cipher info");
#else
    Require(ciphers.empty() && !GetCipherInfo("aes-128-gcm"), "disabled cipher discovery");
#endif
#if XOS_CRYPTO_HAS_HASH
    Require(std::ranges::find(hashes, "sha256") != hashes.end(), "digest discovery");
#else
    Require(hashes.empty(), "disabled digest discovery");
#endif
    Require(GetMacs().empty() != (XOS_CRYPTO_HAS_MAC != 0), "MAC discovery follows build");
    Require(GetCurves().empty() != (XOS_CRYPTO_HAS_ECDH != 0), "curve discovery follows build");
    Require(!GetCipherInfo("invalid-cipher").has_value(), "unknown cipher info");
    std::function<void()> queued;
    auto                  result =
        Submit([&](auto operation) { queued = std::move(operation); }, [] { return RandomInt(1); });
    Require(
        result.wait_for(std::chrono::seconds(0)) == std::future_status::timeout,
        "async work is queued");
    queued();
    Require(result.get() == 0, "async result");
}

/**
 * @brief Checks random data contracts and prime generation.
 */
void Numbers() {
    Require(RandomBytes(18).size() == 18, "randomBytes size");
    Bytes destination(20, 0);
    RandomFillSync(destination, 3, 8);
    Require(destination.front() == 0 && destination.back() == 0, "randomFillSync subrange");
    Require(RandomInt(-3, -2) == -3, "randomInt range");
    Require(RandomUUID()[14] == '4' && RandomUUIDv7()[14] == '7', "UUID versions");
    Reject([] { static_cast<void>(TimingSafeEqual({}, AsBytes("a"))); }, "length mismatch");
#if XOS_CRYPTO_HAS_PRIME
    const Bytes prime{101};
    const Bytes composite{99};
    Require(CheckPrimeSync(prime) && !CheckPrimeSync(composite), "checkPrime");
    const auto constrained = GeneratePrimeSync(32, true, Bytes{4}, Bytes{3});
    Require(
        constrained.size() == 4 && (constrained.back() & 3) == 3 && CheckPrimeSync(constrained),
        "safe prime with modular constraint");
    Reject(
        [] { static_cast<void>(GeneratePrimeSync(32, true, Bytes{4}, Bytes{1})); },
        "impossible safe-prime constraint");
    Require(CheckPrimeSync(GeneratePrimeSync(32, true)), "generatePrime");
#endif
}

}  // namespace

/**
 * @brief Runs all native crypto checks and reports the first failure.
 * @return Zero on success.
 */
int main(int argc, char** argv) {
    if (argc == 2 && std::string_view(argv[1]) == "--no-provider") {
        return IsCurrentSystemSupported() == XOS::SystemSupport::UNSUPPORTED &&
                       GetHashes().empty() && GetCiphers().empty() && GetMacs().empty()
                   ? 0
                   : 1;
    }
    const std::pair<std::string_view, void (*)()> tests[] = {
        {                 "digests and KDFs",                  DigestsAndKdfs                                             },
#if XOS_CRYPTO_HAS_CIPHER
        {                          "AES-GCM",
         [] {
         Aead("aes-128-gcm", 16, "6bedb6a20f96d4fd8144a6", "1a8ed2fdb9116828adcaa366ad91046b");
         }                                                                                                                },
        {                          "AES-CCM", [] { Aead("aes-128-ccm", 8, "06a233de8d94f0296cb1af", "af2a52ab3b831ce4"); }},
        {                          "AES-OCB",
         [] { Aead("aes-128-ocb", 12, "2929b19cd94f95950e05ad", "643633e341a1d06b6c110d8d"); }                            },
#endif
        {              "keys and signatures",                                                                         Keys},
        {                     "certificates",                                                                 Certificates},
        {                    "key agreement",                                                                    Agreement},
        {"algorithm discovery and scheduler",                                                                      Runtime},
        {           "random data and primes",                                                                      Numbers},
    };
    for (const auto& [name, run] : tests) {
        std::cout << name << std::endl;
        try {
            run();
        } catch (const std::exception& error) {
            std::cerr << name << ": " << error.what() << '\n';
            return 1;
        }
    }
    return 0;
}
