/**
 * @file dialog.h
 * @brief Unifies client-area dialog decorations, preserving native window shadows.
 */

#ifndef APP_POCKET_FOLDER_PLATFORM_DIALOG_H
#define APP_POCKET_FOLDER_PLATFORM_DIALOG_H

#include <components/ui/platform/window-options.h>
#ifdef __APPLE__
#include <components/ui/view/interaction/file-picker-window.h>
#endif

namespace XOS::PocketFolder::Platform {

#ifdef __APPLE__
/**
 * @brief Present a file, directory or save sheet on the calling native window.
 * @param options Requested selection type, owner and suggested file name.
 * @param complete Receives the chosen path or cancellation after dismissal.
 * @return True if the sheet was started.
 */
[[nodiscard]] bool ShowSystemPicker(
    const UI::FilePickerOptions&     options,
    UI::FilePickerWindow::Completion complete);
#endif

/**
 * @brief Extend the client background through the title area of owner-modal windows.
 * @param options Dialog options before opening the native window.
 * @param customClose True for forms with a close button in their client header.
 */
inline void ConfigureDialog(UI::WindowOptions& options, bool customClose = false) {
#ifdef __APPLE__
    options.extend_content_into_titlebar_ = true;
    options.hide_titlebar_buttons_        = customClose;
#else
    (void)customClose;
    options.borderless_ = true;
#endif
    options.draggable_   = true;
    options.render_mode_ = UI::RenderMode::CPU;
}

}  // namespace XOS::PocketFolder::Platform

#endif  // APP_POCKET_FOLDER_PLATFORM_DIALOG_H
