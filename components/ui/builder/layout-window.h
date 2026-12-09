/**
 * @file layout-window.h
 * @brief Opens a desktop window from an XML layout and an optional theme file.
 */

#ifndef NXR_UI_BUILDER_LAYOUT_WINDOW_H
#define NXR_UI_BUILDER_LAYOUT_WINDOW_H

#include "layout-builder.h"

#include "platform/window-options.h"
#include "view/base/element-host.h"

namespace XOS::UI {

class Application;

/**
 * @brief Configures the native frame and XML content of a desktop window.
 */
struct LayoutWindowOptions {
    /**
     * @brief Initial native window settings, including the per-window renderer.
     */
    WindowOptions window_;

    /**
     * @brief Existing XML options for event bindings, the view registry, theme and assets.
     */
    LayoutOptions layout_;

    /**
     * @brief Optional theme file relative to the layout file's directory.
     * @details When supplied, this file provides the theme for this build.
     */
    std::filesystem::path theme_file_;

    /**
     * @brief Optional theme package relative to the layout file's directory.
     */
    std::filesystem::path theme_package_;

    /**
     * @brief Package variant, or empty to use the manifest default.
     */
    std::string theme_variant_;
};

/**
 * @brief Build the XML scene completely, then open its native window.
 * @param app Application which owns the window.
 * @param file Local UTF-8 layout.
 * @param options Window properties and layout options.
 * @param error Cleared on success, or set to a file-aware diagnostic.
 * @return Shared scene retained by the window until close, or null on failure.
 * @details Configure the application's LocalizationManager before loading localized layouts.
 */
[[nodiscard]] std::shared_ptr<ElementHost> OpenLayoutWindow(
    Application&                 app,
    const std::filesystem::path& file,
    const LayoutWindowOptions&   options,
    std::string&                  error);

/**
 * @brief Open a local XML layout with default window and layout settings.
 * @param app Application which owns the window.
 * @param file Local UTF-8 layout.
 * @param error Cleared on success, or set to a file-aware diagnostic.
 * @return Shared scene or null on failure.
 */
[[nodiscard]] inline std::shared_ptr<ElementHost> OpenLayoutWindow(
    Application& app, const std::filesystem::path& file, std::string& error) {
    return OpenLayoutWindow(app, file, {}, error);
}

}

#endif
