/**
 * @file color-picker-window.h
 * @brief Provides a native tool window for selecting an ARGB color.
 */

#ifndef NXR_UI_VIEW_X_COLOR_PICKER_WINDOW_H
#define NXR_UI_VIEW_X_COLOR_PICKER_WINDOW_H

#include "../../backend/window-appearance.h"
#include "../../backend/window-options.h"

#include "include/core/SkColor.h"
#include "include/core/SkSize.h"

#include <functional>
#include <memory>
#include <optional>
#include <string>

namespace XOS::UI {

class Application;
class ElementGroup;
class Window;

/**
 * @brief Offers precise color input and interactive Skia color selection.
 */
class ColorPickerWindow final {
public:

    /**
     * @brief Receives the current color whenever a valid edit changes it.
     */
    using Preview = std::function<void(SkColor)>;

    /**
     * @brief Receives the applied color, or no color after cancellation.
     */
    using Completion = std::function<void(std::optional<SkColor>)>;

    /**
     * @brief Opaque blue for a fresh picker. A supplied color always wins, including ARGB zero.
     */
    static constexpr SkColor default_color_ = 0xFF2865E6;

    /**
     * @brief Open with the default color and an optional live preview.
     * @param app Application responsible for dispatching window events.
     * @param options Configuration for this request.
     * @param completed Completion handler for the request.
     * @param preview Preview handler for intermediate changes.
     * @return Shared window, or null if unavailable.
     */
    [[nodiscard]] static std::shared_ptr<Window>
    Open(Application& app, WindowOptions options, Completion completed, Preview preview = {});

    /**
     * @brief Open an activating, owner-modal tool window with a client-painted, draggable heading.
     * @details The heading uses the body palette. AppKit keeps the native corners and shadow
     *          and can show native buttons when custom_title_bar_ is requested explicitly.
     * @param app Application that owns the native window.
     * @param options Window options including the owner, title and preferred renderer.
     * @param initial Initial color including alpha.
     * @param completed Receiver called once after the native window closes.
     * @param preview Optional synchronous receiver for valid changes before confirmation.
     * @return The open window or null on failure.
     */
    [[nodiscard]] static std::shared_ptr<Window> Open(
        Application&  app,
        WindowOptions options,
        SkColor       initial   = default_color_,
        Completion    completed = {},
        Preview       preview   = {});

    /**
     * @brief Embed a fresh picker with an application callback.
     * @param completed Completion handler for the request.
     * @param preview Preview handler for intermediate changes.
     * @param appearance Active system or application appearance.
     * @return Shared element group, or null if unavailable.
     */
    [[nodiscard]] static std::shared_ptr<ElementGroup>
    CreateContent(Completion completed, Preview preview = {}, WindowAppearance appearance = {});

    /**
     * @brief Build the picker for use inside another view tree.
     * @param initial Initial color including alpha.
     * @param completed Receiver for Apply and Cancel actions.
     * @param preview Optional receiver for valid changes.
     * @param appearance Light or dark presentation for the embedding window.
     * @return Detached content, or null if construction fails.
     */
    [[nodiscard]] static std::shared_ptr<ElementGroup> CreateContent(
        SkColor          initial    = default_color_,
        Completion       completed  = {},
        Preview          preview    = {},
        WindowAppearance appearance = {});

    /**
     * @brief Get the embedded content size without the window heading, in logical pixels.
     * @return Fixed layout size.
     */
    [[nodiscard]] static SkISize GetContentSize() noexcept;

    /**
     * @brief Encode a selected color for framework attributes (RGB or alpha-first ARGB).
     * @param color Resolved Skia color.
     * @return Uppercase hexadecimal color with a leading hash.
     */
    [[nodiscard]] static std::string FormatHex(SkColor color);
};

}

#endif
