/**
 * @file turn.h
 * @brief A user message and all model or tool items produced before completion.
 */

#ifndef APP_SR3D_AI_TURN_H
#define APP_SR3D_AI_TURN_H

#include "item.h"

#include <vector>

namespace XOS::Sr3d::Detail::Ai {

/**
 * @brief Only successful remote turns from the same connection generation are replayable.
 */
struct Turn {
    /**
     * @brief Document-local identifier that remains stable when history is reordered.
     */
    Id id_{};

    /**
     * @brief Connection revision used to prevent replay across configuration changes.
     */
    Id generation_{};

    /**
     * @brief Current state. A terminal turn cannot accept another reply.
     */
    Status status_ = Status::IN_PROGRESS;

    /**
     * @brief Chronological entries, beginning with exactly one user message.
     */
    std::vector<Item> items_;
};

}

#endif
