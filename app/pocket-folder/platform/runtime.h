/**
 * @file runtime.h
 * @brief Defines the desktop session, taskbar menu and activation contract.
 */

#ifndef APP_POCKET_FOLDER_PLATFORM_RUNTIME_H
#define APP_POCKET_FOLDER_PLATFORM_RUNTIME_H

#include "desktop.h"
#include <memory>
#include <vector>

namespace XOS::PocketFolder::Platform {

/**
 * @brief Single-instance admission result before creating any UI or opening storage.
 */
enum class Admission {
    PRIMARY,
    NOTIFIED,
    FAILED
};

/**
 * @brief Commands retain the exact target associated with a displayed menu entry.
 */
enum class Action {
    NONE,
    SHOW,
    FOLDER,
    EXIT
};

/**
 * @brief Tray action dispatched from a native menu to the owning UI thread.
 */
struct Command {
    /**
     * @brief Selected operation.
     */
    Action action_ = Action::NONE;

    /**
     * @brief Localized native menu caption.
     */
    std::string title_;

    /**
     * @brief Mounted directory for FOLDER, empty to show mount management.
     */
    std::string path_;

    /**
     * @brief Compare rendered menu content to avoid redundant system calls.
     * @param other Menu item from the previous refresh.
     * @return True if unchanged.
     */
    bool operator==(const Command& other) const = default;
};

/**
 * @brief Owns process admission and a single tray registration.
 */
class Runtime final {
public:

    /**
     * @brief Allocate inactive native state.
     */
    Runtime();

    /**
     * @brief Remove the icon and release admission after all windows close.
     */
    ~Runtime();

    /**
     * @brief Acquire the current user session or signal its primary process.
     * @param profile Absolute directory containing the instance lock.
     * @return Result of the atomic election and wake request.
     */
    [[nodiscard]] Admission Acquire(const std::filesystem::path& profile = Profile());

    /**
     * @brief Install or update the native menu.
     * @param items Ordered commands, including the explicit exit action.
     * @return True when the menu is registered.
     */
    [[nodiscard]] bool Publish(const std::vector<Command>& items);

    /**
     * @brief Advance the indicator and deliver a pending command.
     * @param frame Current breathing animation frame.
     * @return A pending command or NONE.
     */
    [[nodiscard]] Command Tick(unsigned frame);

private:

    struct Native;

    /**
     * @brief Hidden OS resources with an out-of-line destructor.
     */
    std::unique_ptr<Native> native_;
};

/**
 * @brief Raise a live owner or its current modal child.
 * @param window Target native window.
 */
void Raise(UI::Window& window);

/**
 * @brief Hide the application while retaining the active tray menu.
 * @param window Main window.
 * @return True if the application remains accessible in the tray.
 */
[[nodiscard]] bool HideToTray(UI::Window& window);

/**
 * @brief Show a mounted folder in the host file manager.
 * @param path UTF-8 directory path.
 * @return True when accepted by the shell.
 */
[[nodiscard]] bool ShowFolder(const std::string& path);

}  // namespace XOS::PocketFolder::Platform

#endif  // APP_POCKET_FOLDER_PLATFORM_RUNTIME_H
