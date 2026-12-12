/**
 * @file client.cc
 * @brief Validates mail account configuration.
 */

#include "client.h"
#include "transport.h"
#include "core/error.h"
#include "common/strings/ascii.h"

namespace Net {
namespace {

/**
 * @brief Validate a server origin for one mail protocol.
 * @param url Configured origin, or empty for an unused service.
 * @param plainScheme Plaintext protocol used with optional TLS upgrade.
 * @param secureScheme Implicit TLS protocol.
 * @throws Error If the selected mail scheme is unavailable in libcurl.
 * @throws std::invalid_argument If a nonempty origin contains an invalid scheme or extra
 * components.
 */
void ValidateOrigin(
    const std::string& url,
    std::string_view   plainScheme,
    std::string_view   secureScheme) {
    if (url.empty()) {
        return;
    }
    Detail::ValidateField(url);
    const auto view = std::string_view(url);
    if (!XOS::Common::EqualsIgnoreAsciiCase(view.substr(0, plainScheme.size()), plainScheme) &&
        !XOS::Common::EqualsIgnoreAsciiCase(view.substr(0, secureScheme.size()), secureScheme)) {
        throw std::invalid_argument("Invalid mail URL scheme");
    }
    auto authority = view.substr(view.find("://") + 3);
    if (authority.ends_with('/')) {
        authority.remove_suffix(1);
    }
    if (authority.empty() || authority.find_first_of("/?#@\\ ") != std::string_view::npos) {
        throw std::invalid_argument("Mail URL must contain only a server and optional port");
    }

    const std::unique_ptr<CURLU, decltype(&curl_url_cleanup)> parsed(curl_url(), curl_url_cleanup);
    if (!parsed) {
        throw std::bad_alloc();
    }
    const auto result = curl_url_set(parsed.get(), CURLUPART_URL, url.c_str(), 0);
    if (result == CURLUE_UNSUPPORTED_SCHEME) {
        throw Error(ErrorKind::UNSUPPORTED, "The linked libcurl lacks the selected mail protocol");
    }
    if (result != CURLUE_OK) {
        throw std::invalid_argument("Invalid mail server origin");
    }
}

}  // namespace

/**
 * @brief Validate and retain the configuration for independent mail transfers.
 * @param options Configured server endpoints, credentials and limits.
 * @throws std::invalid_argument If the configuration contains invalid origins, credentials or
 * limits.
 */
MailClient::MailClient(MailOptions options) {
    Detail::InitializeCurl();
#if NXR_NET_HAS_SMTP
    ValidateOrigin(options.smtp_url_, "smtp://", "smtps://");
#endif
#if NXR_NET_HAS_IMAP
    ValidateOrigin(options.imap_url_, "imap://", "imaps://");
#endif
#if NXR_NET_HAS_POP3
    ValidateOrigin(options.pop3_url_, "pop3://", "pop3s://");
#endif
    Detail::ValidateField(options.username_);
    Detail::ValidateField(options.password_);
    if (options.max_message_bytes_ == 0 ||
        (options.username_.empty() && !options.password_.empty())) {
        throw std::invalid_argument("Invalid mail byte limit or credentials");
    }
    Detail::TimeoutMilliseconds(options.connect_timeout_);
    Detail::TimeoutMilliseconds(options.timeout_);
    options.ca_file_ = Detail::ResolveTrustFile(std::move(options.ca_file_));
    options_ = std::make_shared<const MailOptions>(std::move(options));
}

}  // namespace Net
