/**
 * @file chat-message.h
 * @brief Describes a synthetic message shown in the chat sample.
 */

#ifndef NXR_UI_SAMPLES_CHAT_CHAT_MESSAGE_H
#define NXR_UI_SAMPLES_CHAT_CHAT_MESSAGE_H

#include <string>

namespace XOS::UI::Sample {

/**
 * @brief Owns message content and the metadata rendered beside it.
 */
struct ChatMessage {
    /**
     * @brief Sender's display name.
     */
    std::string sender_;

    /**
     * @brief Short text rendered in the sender avatar.
     */
    std::string avatar_;

    /**
     * @brief Hexadecimal background color of the sender avatar.
     */
    std::string color_;

    /**
     * @brief Display time formatted as hours and minutes.
     */
    std::string time_;

    /**
     * @brief Message body in UTF-8.
     */
    std::string text_;

    /**
     * @brief Relative file name for an optional inline photo.
     */
    std::string photo_ = {};

    /**
     * @brief True for messages published by the current user.
     */
    bool outgoing_ = false;

    /**
     * @brief Premeasured height for longer user messages, or zero for a sample row.
     */
    float height_ = 0;
};

}

#endif
