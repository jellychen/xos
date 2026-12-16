/**
 * @file desktop.h
 * @brief Abstracts host paths, exclusive file creation and the non-client frame.
 */

#ifndef APP_POCKET_FOLDER_PLATFORM_DESKTOP_H
#define APP_POCKET_FOLDER_PLATFORM_DESKTOP_H

#include <components/strata/fs/dev.h>
#include <components/ui/platform/window.h>
#include <components/ui/platform/window-options.h>
#include <components/ui/view/base/element-group.h>
#include <cstdint>

namespace XOS::PocketFolder::Platform {

/**
 * @brief Query installed physical memory for the per-disk automatic cache policy.
 * @return Bytes of physical memory or zero when unavailable.
 */
[[nodiscard]] std::uint64_t PhysicalMemory() noexcept;

/**
 * @brief System registration for the current application bundle.
 */
enum class LoginState {
    UNAVAILABLE,
    DISABLED,
    ENABLED,
    APPROVAL
};

/**
 * @brief Read the native login item without changing its registration.
 * @return Current system state.
 */
[[nodiscard]] LoginState LoginStatus();

/**
 * @brief Update the login item following an explicit switch action.
 * @param enabled Whether the application should open on login.
 * @return True if the requested state was accepted by the system.
 */
[[nodiscard]] bool SetLoginEnabled(bool enabled);

/**
 * @brief Open the system login item approval page.
 */
void ReviewLogin();

/**
 * @brief Locate assets relative to the installed executable.
 * @return Directory containing the deployed assets.
 */
[[nodiscard]] std::filesystem::path Assets();

/**
 * @brief Locate the per-user settings folder.
 * @return Absolute profile path, empty if unavailable.
 */
[[nodiscard]] std::filesystem::path Profile();

/**
 * @brief Resolve the current user's desktop, including redirected locations.
 * @return Absolute folder or an empty path if unavailable.
 */
[[nodiscard]] std::filesystem::path DesktopDirectory();

/**
 * @brief Select an initial supported language for a fresh profile.
 * @return Language identifier.
 */
[[nodiscard]] std::string Language();

/**
 * @brief Derive a local preferences namespace for the physical disk file.
 * @param path Existing storage file.
 * @return Host identifier or empty when no reliable identity is available.
 */
[[nodiscard]] std::string DiskIdentity(const std::filesystem::path& path);

/**
 * @brief Reserve a new file without truncating existing contents.
 * @param path Absolute destination.
 * @return Creation status.
 */
[[nodiscard]] Strata::Dev::Status Reserve(const std::filesystem::path& path);

/**
 * @brief Configure platform decorations before opening a main window.
 * @param options Client size and native window flags.
 */
void Configure(UI::WindowOptions& options);

/**
 * @brief Configure a frameless desktop without shrinking the application's content.
 * @param options Main window options.
 */
void ConfigureClientFrame(UI::WindowOptions& options);

/**
 * @brief Render client decorations with the native window command policy.
 * @param root Vertical layout.
 * @param window Parent window, borrowed for frame actions.
 * @param title Current disk name or application title.
 */
void ClientCaption(UI::ElementGroup& root, UI::Window& window, std::string_view title);

/// AppKit owns the title bar. Other hosts expose caption actions through the UI backend.
#ifdef __APPLE__
inline constexpr bool kClientFrame = false;
#else
inline constexpr bool kClientFrame = true;
#endif

}  // namespace XOS::PocketFolder::Platform

#endif  // APP_POCKET_FOLDER_PLATFORM_DESKTOP_H
