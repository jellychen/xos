/**
 * @file conversation.h
 * @brief Stores local conversation data for the desktop chat demonstration.
 */

#ifndef NXR_UI_SAMPLES_CHAT_CONVERSATION_H
#define NXR_UI_SAMPLES_CHAT_CONVERSATION_H

#include "chat-message.h"

#include <optional>
#include <string>
#include <vector>

namespace XOS::UI::Sample {

/**
 * @brief Owns a conversation and its local interaction state.
 */
struct Conversation {
    /**
     * @brief Conversation name used in the list and header.
     */
    std::string title_;

    /**
     * @brief Short text shown on the conversation avatar.
     */
    std::string avatar_;

    /**
     * @brief Hexadecimal color for the avatar's background.
     */
    std::string color_;

    /**
     * @brief Names shown in the information pane.
     */
    std::vector<std::string> members_;

    /**
     * @brief Messages in chronological display order.
     */
    std::vector<ChatMessage> messages_;

    /**
     * @brief Number of unread messages until the conversation is opened.
     */
    unsigned unread_ = 0;

    /**
     * @brief Unsent text restored when the conversation is selected again.
     */
    std::string draft_ = {};

    /**
     * @brief Last recorded logical scroll position, empty to start at the latest message.
     */
    std::optional<double> scroll_ = {};
};

/**
 * @brief Create fictional contacts and a populated conversation for the first view.
 * @return Local conversations in sidebar order.
 */
[[nodiscard]] std::vector<Conversation> CreateConversations();

}

#endif
