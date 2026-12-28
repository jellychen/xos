/**
 * @file connection.h
 * @brief Hold credentials only for the lifetime of a document.
 */

#ifndef APP_SR3D_AI_CONNECTION_H
#define APP_SR3D_AI_CONNECTION_H

#include <string>
#include <string_view>

namespace XOS::Sr3d::Detail::Ai {

/**
 * @brief Provider configuration for either HTTP protocol. Never serialize this type or include it
 * in an event.
 */
struct Connection {
    /**
     * @brief Validated endpoint including the complete API path.
     */
    std::string url_;

    /**
     * @brief Provider model identifier supplied by the user.
     */
    std::string model_;

    /**
     * @brief In-memory bearer credential, never included in history or events.
     */
    std::string token_;

    /**
     * @brief Explicit opt-in to the three scene operations, off by default.
     */
    bool tools_{};

    /**
     * @brief Validate settings before any authorization header is created.
     * @param previous Last applied settings used only for a matching endpoint.
     * @return Empty text on success or a static localization key.
     */
    [[nodiscard]] std::string_view Validate(const Connection& previous);
};

/**
 * @brief Remove surrounding whitespace without changing internal line breaks.
 * @param text Borrowed UTF-8 content.
 * @return Owned text, empty for whitespace-only input.
 */
[[nodiscard]] std::string Trim(std::string_view text);

}

#endif
