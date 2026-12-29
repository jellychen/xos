/**
 * @file dialog.h
 * @brief Opens a custom component tree in a native owner-modal window.
 */

#ifndef NXR_UI_VIEW_X_DIALOG_H
#define NXR_UI_VIEW_X_DIALOG_H

#include "../../backend/window-options.h"

#include <functional>

namespace XOS::UI {

class Application;
class Element;

/**
 * @brief Hosts an arbitrary detached XML or C++ view tree in an owner-modal window.
 */
class Dialog final {
public:

    /**
     * @brief Attach the content and keep its host alive until the dialog closes.
     * @param app Application which owns the parent window.
     * @param options Dialog window options with a live owner from the same application.
     * @param content Detached content built from XML or C++.
     * @param onClosed Optional result receiver after native teardown and input restoration.
     * @return Native window which may be closed explicitly, or null when opening fails.
     * @details Application teardown releases the dialog without invoking user callbacks.
     */
    [[nodiscard]] static std::shared_ptr<Window> Open(
        Application&             app,
        WindowOptions            options,
        std::shared_ptr<Element> content,
        std::function<void()>    onClosed = {});
};

}

#endif
