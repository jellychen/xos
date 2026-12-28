/**
 * @file presentation.h
 * @brief Route assistant presentation requests through the owning document.
 */

#ifndef APP_SR3D_AI_PRESENTATION_H
#define APP_SR3D_AI_PRESENTATION_H

namespace XOS::Sr3d::Detail {

/**
 * @brief Document-local presentation events sent by the tab strip and panel.
 */
enum class AssistantAction {
    /**
     * @brief Open, restore or hide the addressed assistant.
     */
    TOGGLE,

    /**
     * @brief Move into the outermost column.
     */
    DOCK,

    /**
     * @brief Release layout space and show the movable panel.
     */
    FLOAT,

    /**
     * @brief Reduce the current panel to its launcher.
     */
    COLLAPSE,

    /**
     * @brief Restore the last expanded placement.
     */
    RESTORE,

    /**
     * @brief Hide the assistant while retaining the conversation.
     */
    CLOSE
};

/**
 * @brief Reflow the document only when the assistant changes presentation.
 */
struct AssistantChanged {};

}

#endif
