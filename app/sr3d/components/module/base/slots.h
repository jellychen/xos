/**
 * @file slots.h
 * @brief Name the extension points supplied by each editing mode.
 */

#ifndef APP_SR3D_COMPONENTS_MODULE_BASE_SLOTS_H
#define APP_SR3D_COMPONENTS_MODULE_BASE_SLOTS_H

#include "base.h"
#include <optional>

namespace XOS::Sr3d::Detail {

/**
 * @brief A detached tree per region. Empty optionals reserve no controls or hit targets.
 */
struct Slots {
    /**
     * @brief Floating contextual toolbar.
     */
    Node header_;
    /**
     * @brief Optional left rail.
     */
    std::optional<Node> tools_;
    /**
     * @brief Mode-specific on-canvas feedback.
     */
    std::optional<Node> overlay_;
    /**
     * @brief Projection controls when available.
     */
    std::optional<Node> navigation_;
    /**
     * @brief Independent scene hierarchy.
     */
    Node scene_;
    /**
     * @brief Persistent mode choices above the independently scrollable inspector.
     */
    std::optional<Node> inspector_bar_;
    /**
     * @brief Scrollable inspector content.
     */
    Node properties_;
    /**
     * @brief Pinned primary action.
     */
    std::optional<Node> footer_;
    /**
     * @brief Input hints for this mode.
     */
    Node status_;
};

}

#endif
