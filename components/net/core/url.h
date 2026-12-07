/**
 * @file url.h
 * @brief Parsed absolute HTTP or WebSocket URL.
 */

#ifndef NXR_NET_CORE_URL_H
#define NXR_NET_CORE_URL_H

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace Net {

/**
 * @brief An owning URL value with non-owning access to its components.
 */
class Url final {
public:

    /**
     * @brief Parse an absolute URL using HTTP, HTTPS, WS or WSS.
     * @param value URL text with any percent-encoded components preserved.
     * @throws std::invalid_argument if the URL is invalid or uses another scheme.
     */
    explicit Url(std::string_view value);

    /**
     * @brief Borrow the complete URL rendered by libcurl.
     * @return View valid while this URL value is alive and unchanged.
     */
    [[nodiscard]] std::string_view String() const noexcept;

    /**
     * @brief Borrow the URL scheme.
     * @return View valid while this URL value is alive and unchanged.
     */
    [[nodiscard]] std::string_view Scheme() const noexcept;

    /**
     * @brief Borrow the URL host.
     * @return View valid while this URL value is alive and unchanged.
     */
    [[nodiscard]] std::string_view Host() const noexcept;

    /**
     * @brief Return the explicit port, if the URL contains one.
     * @return Explicit numeric port, or an empty optional.
     */
    [[nodiscard]] std::optional<std::uint16_t> Port() const noexcept;

    /**
     * @brief Borrow the URL path.
     * @return View valid while this URL value is alive and unchanged.
     */
    [[nodiscard]] std::string_view Path() const noexcept;

    /**
     * @brief Borrow the percent-encoded query without its leading question mark.
     * @return Query view, or an empty view when no query was supplied.
     */
    [[nodiscard]] std::string_view Query() const noexcept;

    /**
     * @brief Borrow the fragment without its leading hash.
     * @return Fragment view, or an empty view when absent.
     */
    [[nodiscard]] std::string_view Fragment() const noexcept;

private:

    /**
     * @brief Owned URL text.
     */
    std::string url_;

    /**
     * @brief Parsed URL scheme.
     */
    std::string scheme_;

    /**
     * @brief Parsed host name or address.
     */
    std::string host_;

    /**
     * @brief Explicit port when present.
     */
    std::optional<std::uint16_t> port_;

    /**
     * @brief Parsed URL path.
     */
    std::string path_;

    /**
     * @brief Owned percent-encoded query.
     */
    std::string query_;

    /**
     * @brief Owned URL fragment.
     */
    std::string fragment_;
};

}  // namespace Net

#endif  // NXR_NET_CORE_URL_H
