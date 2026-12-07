/**
 * @file openssl-context.cc
 * @brief Loads TLS credentials and configures OpenSSL server sessions.
 */

#include "../../tls-context.h"
#include "openssl-session.h"

#include "../../../../common/functional/scope-exit.h"

#include <fstream>

#include <openssl/err.h>
#include <openssl/pem.h>

namespace XOS::Service::Detail {
namespace {

/**
 * @brief Load a bounded PEM file through filesystem-native path handling.
 * @param path Local certificate or private-key path.
 * @param error Output file error.
 * @return Owned PEM bytes, or an empty string on failure.
 */
std::string ReadPem(const std::filesystem::path& path, std::error_code& error) {
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file) {
        error = std::make_error_code(std::errc::io_error);
        return {};
    }
    const auto size = file.tellg();
    if (size <= 0 || size > 4 * 1024 * 1024) {
        error = std::make_error_code(std::errc::invalid_argument);
        return {};
    }
    std::string data(static_cast<std::size_t>(size), '\0');
    file.seekg(0);
    if (!file.read(data.data(), static_cast<std::streamsize>(data.size()))) {
        error = std::make_error_code(std::errc::io_error);
        return {};
    }
    return data;
}

/**
 * @brief Load a PEM leaf certificate followed by its intermediate certificates.
 * @param context Server TLS context.
 * @param pem Borrowed PEM bytes.
 * @return True when the chain was loaded.
 */
bool LoadChain(SSL_CTX* context, const std::string& pem) {
    std::unique_ptr<BIO, decltype(&BIO_free)> reader(
        BIO_new_mem_buf(pem.data(), static_cast<int>(pem.size())), BIO_free);
    if (!reader) {
        return false;
    }
    std::unique_ptr<X509, decltype(&X509_free)> leaf(
        PEM_read_bio_X509_AUX(reader.get(), nullptr, nullptr, nullptr), X509_free);
    if (!leaf || SSL_CTX_use_certificate(context, leaf.get()) != 1) {
        return false;
    }
    while (true) {
        ERR_clear_error();
        std::unique_ptr<X509, decltype(&X509_free)> certificate(
            PEM_read_bio_X509(reader.get(), nullptr, nullptr, nullptr), X509_free);
        if (!certificate) {
            return ERR_GET_REASON(ERR_peek_last_error()) == PEM_R_NO_START_LINE;
        }
        if (SSL_CTX_add1_chain_cert(context, certificate.get()) != 1) {
            return false;
        }
    }
}

/**
 * @brief Decline OpenSSL's interactive password prompt for encrypted keys.
 * @param buffer OpenSSL password buffer, unused.
 * @param size Buffer size, unused.
 * @param writing Password request direction, unused.
 * @param context Optional password context, unused.
 * @return Zero to indicate that no password was supplied.
 */
int NoPassword(char* /*buffer*/, int /*size*/, int /*writing*/, void* /*context*/) {
    return 0;
}

/**
 * @brief Load an unencrypted PEM private key and verify that it matches the leaf certificate.
 * @param context Server TLS context.
 * @param pem Borrowed PEM bytes.
 * @return True when the key matches and was accepted.
 */
bool LoadKey(SSL_CTX* context, const std::string& pem) {
    std::unique_ptr<BIO, decltype(&BIO_free)> reader(
        BIO_new_mem_buf(pem.data(), static_cast<int>(pem.size())), BIO_free);
    if (!reader) {
        return false;
    }
    std::unique_ptr<EVP_PKEY, decltype(&EVP_PKEY_free)> key(
        PEM_read_bio_PrivateKey(reader.get(), nullptr, NoPassword, nullptr), EVP_PKEY_free);
    return key && SSL_CTX_use_PrivateKey(context, key.get()) == 1 &&
           SSL_CTX_check_private_key(context) == 1;
}

/**
 * @brief Select HTTP/1.1 when the client offers it.
 * @param ssl Current TLS session, unused.
 * @param selected Receives a borrowed pointer to the client's offered protocol.
 * @param size Receives the selected protocol length.
 * @param offered Borrowed list of length-prefixed client protocols.
 * @param length Byte length of the client list.
 * @param context Optional callback state, unused.
 * @return OpenSSL ALPN selection status.
 */
int SelectHttp(
    SSL* /*ssl*/,
    const unsigned char** selected,
    unsigned char*        size,
    const unsigned char*  offered,
    unsigned              length,
    void* /*context*/) {
    static constexpr unsigned char kHttp[] = {8, 'h', 't', 't', 'p', '/', '1', '.', '1'};
    unsigned char*                 match   = nullptr;
    const auto result = SSL_select_next_proto(&match, size, kHttp, sizeof(kHttp), offered, length);
    if (result == OPENSSL_NPN_NEGOTIATED) {
        *selected = match;
        return SSL_TLSEXT_ERR_OK;
    }
    return SSL_TLSEXT_ERR_ALERT_FATAL;
}

/**
 * @brief Retains one configured OpenSSL server context.
 */
class OpenSslContext final : public TlsContext {
public:

    /**
     * @brief Adopt the initialized OpenSSL context.
     * @param context Owned server configuration.
     */
    explicit OpenSslContext(std::unique_ptr<SSL_CTX, decltype(&SSL_CTX_free)>&& context)
        : context_(std::move(context)) {
    }

    /**
     * @brief Create a server SSL object with separate memory BIOs for both directions.
     * @return New session or null on OpenSSL resource failure.
     */
    std::unique_ptr<TlsSession> Start() const override {
        std::unique_ptr<SSL, decltype(&SSL_free)> ssl(SSL_new(context_.get()), SSL_free);
        std::unique_ptr<BIO, decltype(&BIO_free)> input(BIO_new(BIO_s_mem()), BIO_free);
        std::unique_ptr<BIO, decltype(&BIO_free)> output(BIO_new(BIO_s_mem()), BIO_free);
        if (!ssl || !input || !output) {
            return {};
        }
        SSL_set_bio(ssl.get(), input.release(), output.release());
        SSL_set_accept_state(ssl.get());
        return std::make_unique<OpenSslSession>(std::move(ssl));
    }

private:

    std::unique_ptr<SSL_CTX, decltype(&SSL_CTX_free)> context_;  ///< Shared server configuration.
};

}  // namespace

/**
 * @brief Build a TLS 1.2+ HTTP/1.1 context and verify its credentials.
 * @param options Local certificate chain and private key paths.
 * @param error Receives an error if setup fails.
 * @return Owned context, or null on failure.
 */
std::unique_ptr<TlsContext> MakeTls(const TlsOptions& options, std::error_code& error) {
    ERR_clear_error();
    const auto cert = ReadPem(options.certificate_, error);
    if (error) {
        return {};
    }
    auto              key = ReadPem(options.private_key_, error);
    Common::ScopeExit clearKey([&]() noexcept { OPENSSL_cleanse(key.data(), key.size()); });
    if (error) {
        return {};
    }
    std::unique_ptr<SSL_CTX, decltype(&SSL_CTX_free)> context(
        SSL_CTX_new(TLS_server_method()), SSL_CTX_free);
    if (!context || SSL_CTX_set_min_proto_version(context.get(), TLS1_2_VERSION) != 1) {
        error = std::make_error_code(std::errc::protocol_not_supported);
        return {};
    }
    SSL_CTX_set_options(context.get(), SSL_OP_NO_COMPRESSION | SSL_OP_NO_RENEGOTIATION);
    SSL_CTX_set_alpn_select_cb(context.get(), SelectHttp, nullptr);
    if (!LoadChain(context.get(), cert) || !LoadKey(context.get(), key)) {
        error = std::make_error_code(std::errc::invalid_argument);
        return {};
    }
    ERR_clear_error();
    return std::make_unique<OpenSslContext>(std::move(context));
}

}  // namespace XOS::Service::Detail
