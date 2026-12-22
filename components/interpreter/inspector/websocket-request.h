/**
 * @file websocket-request.h
 * @brief Parses one HTTP discovery request or WebSocket upgrade for the local
 * debugger.
 */

#ifndef COMPONENTS_INTERPRETER_INSPECTOR_WEBSOCKET_REQUEST_H
#define COMPONENTS_INTERPRETER_INSPECTOR_WEBSOCKET_REQUEST_H

#include <cstdint>
#include <string>
#include <string_view>

namespace XOS::Interpreter::Detail {

/**
 * @brief Borrows fields from one complete HTTP header until the input buffer
 * changes.
 */
class WebSocketRequest final {
public:

    /**
     * @brief Read a single HTTP/1.1 request without a body.
     * @param headers Borrowed request through the terminating blank line. Keep alive
     * while reading fields.
     * @return True on success. Discard this object on failure.
     */
    [[nodiscard]] bool Parse(std::string_view headers) noexcept;

    /**
     * @brief Check the loopback authority and the optional browser origin.
     * @param port Bound TCP port in host byte order.
     * @return True for direct clients or recognized DevTools origins on this listener.
     * @throws std::bad_alloc If formatting the port fails.
     */
    [[nodiscard]] bool IsLocal(std::uint16_t port) const;

    /**
     * @brief Check the method accepted by the discovery and upgrade routes.
     * @return True for an exact GET method.
     */
    [[nodiscard]] bool IsGet() const noexcept;

    /**
     * @brief Read the target path without the query string.
     * @return View valid until the request header buffer changes.
     */
    [[nodiscard]] std::string_view GetPath() const noexcept;

    /**
     * @brief Validate the version and nonce and derive the RFC 6455 response.
     * @return Owned Sec-WebSocket-Accept value, or an empty string for an invalid
     * upgrade.
     * @throws std::bad_alloc If allocating a Base64 buffer fails.
     */
    [[nodiscard]] std::string GetAcceptKey() const;

private:

    /**
     * @brief Retain only routing and upgrade fields, rejecting ambiguous duplicates.
     * @param line Header line without its CRLF terminator.
     * @return True if this field can be accepted or ignored.
     */
    [[nodiscard]] bool ReadField(std::string_view line) noexcept;

    /**
     * @brief Method, query-free path, authority and optional browser origin borrowed
     * from the request.
     */
    std::string_view method_;
    std::string_view path_;
    std::string_view host_;
    std::string_view origin_;

    /**
     * @brief Protocol name, connection tokens, protocol version and Base64 nonce for the
     * upgrade.
     */
    std::string_view upgrade_;
    std::string_view connection_;
    std::string_view version_;
    std::string_view key_;
};

}  // namespace XOS::Interpreter::Detail

#endif  // COMPONENTS_INTERPRETER_INSPECTOR_WEBSOCKET_REQUEST_H
