/**
 * @file reply.h
 * @brief Owned result returned by Net to the originating tab's UI thread.
 */

#ifndef APP_SR3D_AI_REPLY_H
#define APP_SR3D_AI_REPLY_H

#include "item.h"

namespace XOS::Sr3d::Detail::Ai {

/**
 * @brief A bounded completion or one allowlisted, parameterless tool request.
 */
struct Reply {
    /**
     * @brief Destination conversation within the owning document.
     */
    Id thread_{};

    /**
     * @brief Originating turn used to ignore replies after cancellation.
     */
    Id turn_{};

    /**
     * @brief Expected network completion ID, zero while idle.
     */
    Id request_{};

    /**
     * @brief Owned UTF-8 text for display, separate from machine-readable tool output.
     */
    std::string text_;

    /**
     * @brief Static translation key on failure, otherwise empty.
     */
    std::string_view error_;

    /**
     * @brief Recognized operation, or NONE for ordinary text.
     */
    Tool tool_ = Tool::NONE;

    /**
     * @brief Opaque provider ID for correlating one request with one result.
     */
    std::string call_id_;
};

}

#endif
