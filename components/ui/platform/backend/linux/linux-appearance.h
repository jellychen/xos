/**
 * @file linux-appearance.h
 * @brief Tracks desktop appearance for the windows of one Linux connection.
 */

#ifndef NXR_UI_PLATFORM_BACKEND_LINUX_LINUX_APPEARANCE_H
#define NXR_UI_PLATFORM_BACKEND_LINUX_LINUX_APPEARANCE_H

#include <memory>

namespace XOS::UI {
class Window;
}

namespace XOS::UI::Detail {

/**
 * @brief Reads the desktop Settings portal on the native event loop when GIO is available.
 */
class LinuxAppearance final {
public:

    /**
     * @brief Attach a window to the effective desktop preferences.
     * @param window Live window owned by this desktop connection.
     */
    void Watch(const std::shared_ptr<Window>& window);

private:

    struct State;

    /**
     * @brief Lazily started portal query and weak window subscriptions.
     */
    std::shared_ptr<State> state_;
};

}

#endif
