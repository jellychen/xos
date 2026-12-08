/**
 * @file window-message.h
 * @brief Defines an in-process message addressed to one UI window.
 */

#ifndef NXR_UI_PLATFORM_WINDOW_MESSAGE_H
#define NXR_UI_PLATFORM_WINDOW_MESSAGE_H

#include <any>
#include <cstdint>

namespace XOS::UI {

/**
 * @brief Carries an application-defined message and its optional owned value.
 */
struct WindowMessage {
    /**
     * @brief Application-defined message identifier.
     */
    std::uint64_t id_ = 0;

    /**
     * @brief Copy-constructible data, or an empty value for a message without data.
     */
    std::any data_;
};

}

#endif
