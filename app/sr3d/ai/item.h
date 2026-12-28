/**
 * @file item.h
 * @brief Typed records displayed and replayed within an assistant turn.
 */

#ifndef APP_SR3D_AI_ITEM_H
#define APP_SR3D_AI_ITEM_H

#include "attachment.h"

#include <cstdint>
#include <string>
#include <string_view>

namespace XOS::Sr3d::Detail::Ai {

/**
 * @brief Increasing identity scoped to a single document.
 */
using Id = std::uint64_t;

/**
 * @brief Lifecycle of a turn or one of its transcript entries.
 */
enum class Status {
    /**
     * @brief Waiting for a model response or tool follow-up.
     */
    IN_PROGRESS,

    /**
     * @brief Completed without further work.
     */
    COMPLETED,

    /**
     * @brief Terminated after a transport or protocol error.
     */
    FAILED,

    /**
     * @brief Stopped by the user or a configuration change.
     */
    INTERRUPTED
};

/**
 * @brief Semantic item roles, independent of transport-specific JSON names.
 */
enum class Kind {
    /**
     * @brief Literal prompt and optional reference image.
     */
    USER_MESSAGE,

    /**
     * @brief Selectable Markdown returned by the service.
     */
    AGENT_MESSAGE,

    /**
     * @brief Validated function request with a correlation ID.
     */
    TOOL_CALL,

    /**
     * @brief Local result paired with one tool request.
     */
    TOOL_RESULT,

    /**
     * @brief Localized failure excluded from replay.
     */
    ERROR,

    /**
     * @brief Local status update excluded from replay.
     */
    NOTICE
};

/**
 * @brief Allowlisted document operations with no model-defined arguments.
 */
enum class Tool {
    /**
     * @brief No local operation requested.
     */
    NONE,

    /**
     * @brief Return aggregate counts, excluding names and geometry.
     */
    STATS,

    /**
     * @brief Fit the entire scene in the viewport.
     */
    FRAME,

    /**
     * @brief Restore the default camera.
     */
    RESET
};

/**
 * @brief Keep human text, a provider correlation ID and structured tool output separate.
 */
struct Item {
    /**
     * @brief Document-local identifier that remains stable when history is reordered.
     */
    Id id_{};

    /**
     * @brief Role used for display and for filtering replayable items.
     */
    Kind kind_{};

    /**
     * @brief Current state. A terminal turn cannot accept another reply.
     */
    Status status_ = Status::COMPLETED;

    /**
     * @brief Owned UTF-8 text for display, separate from machine-readable tool output.
     */
    std::string text_;

    /**
     * @brief Recognized operation, or NONE for ordinary text.
     */
    Tool tool_ = Tool::NONE;

    /**
     * @brief Opaque provider ID for correlating one request with one result.
     */
    std::string call_id_;

    /**
     * @brief Serialized tool result returned to the originating service.
     */
    std::string output_;

    /**
     * @brief Optional image belonging only to this prompt.
     */
    std::optional<Attachment> image_;
};

}

#endif
