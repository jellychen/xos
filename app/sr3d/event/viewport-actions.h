/**
 * @file viewport-actions.h
 * @brief Describe the target of a viewport command independently of the focused widget.
 */

#ifndef APP_SR3D_EVENT_VIEWPORT_ACTIONS_H
#define APP_SR3D_EVENT_VIEWPORT_ACTIONS_H

namespace XOS::Sr3d::Detail {

/**
 * @brief Immutable capabilities for the active document, shared by menus and shortcuts.
 */
struct ViewportActions {
    /**
     * @brief There is a target to frame, even when a workspace must retain its subject.
     */
    bool selected_ = false;
    /**
     * @brief The user can clear this selection without leaving a tool without a subject.
     */
    bool clearable_ = false;
    /**
     * @brief The entire selection is eligible for removal in its own domain.
     */
    bool removable_ = false;
    /**
     * @brief Address components of the editable cage, never its document root.
     */
    bool parts_ = false;
};

}

#endif
