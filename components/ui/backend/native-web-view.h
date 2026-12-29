/**
 * @file native-web-view.h
 * @brief Defines the platform browser embedded in a desktop window.
 */

#ifndef NXR_UI_BACKEND_NATIVE_WEB_VIEW_H
#define NXR_UI_BACKEND_NATIVE_WEB_VIEW_H

#include "web-navigation-state.h"

#include "include/core/SkRect.h"
#include "include/core/SkRefCnt.h"
#include "include/core/SkSize.h"

#include <functional>
#include <optional>
#include <string_view>

class SkImage;
class SkCanvas;

namespace XOS::UI {
struct KeyEvent;
struct PointerEvent;
struct TextInputEvent;
struct TextInputState;
enum class TextInputQuery;
}

namespace XOS::UI::Detail {

/**
 * @brief Presents browser content in a native child of the Skia window.
 * @details All calls and completion notifications run on the owning UI thread.
 */
class NativeWebView {
public:

    /**
     * @brief Report whether asynchronous browser initialization succeeded.
     */
    using ReadyCallback = std::function<void(bool)>;

    /**
     * @brief Decide whether to allow a top-level navigation to its supplied URL.
     */
    using NavigationPolicy = std::function<bool(std::string_view)>;

    /**
     * @brief Observe a navigation phase, its URL and any native error description.
     */
    using NavigationObserver =
        std::function<void(WebNavigationPhase, std::string_view, std::string_view)>;

    /**
     * @brief Receive an owned JavaScript result as JSON, or an error if evaluation failed.
     */
    using ScriptCallback = std::function<void(std::optional<std::string>, std::string)>;

    /**
     * @brief Commands applied to an initialized native browser.
     */
    enum class Command {
        /**
         * @brief Reload the active page.
         */
        RELOAD,

        /**
         * @brief Cancel an active load.
         */
        STOP,

        /**
         * @brief Move to the previous history item.
         */
        BACK,

        /**
         * @brief Move to the next history item.
         */
        FORWARD,
    };

    /**
     * @brief Retire the browser before the native parent is destroyed.
     */
    virtual ~NativeWebView() = default;

    /**
     * @brief Move and clip the browser without reloading or shrinking its layout viewport.
     * @param bounds Entire browser viewport in window-local logical pixels.
     * @param clip Visible portion in window-local logical pixels. Empty hides the browser.
     * @param scale Window pixel scale.
     */
    virtual void Place(const SkRect& bounds, const SkRect& clip, float scale) = 0;

    /**
     * @brief Replace the requested document, including during asynchronous startup.
     * @param content UTF-8 URL or HTML, borrowed for the duration of the call.
     * @param html True for literal HTML.
     */
    virtual void Navigate(std::string_view content, bool html) = 0;

    /**
     * @brief Apply the user agent string before the next request.
     * @param value UTF-8 override, empty for the platform identity.
     * @return True when applied or queued during startup.
     */
    virtual bool SetUserAgent(std::string_view value) = 0;

    /**
     * @brief Handle an explicit browser command.
     * @param command Requested native operation.
     * @return True when the browser accepted it. Stop may cancel a source queued during startup.
     */
    virtual bool Perform(Command command) = 0;

    /**
     * @brief Read active document and history state from the browser.
     * @return Owned current navigation snapshot.
     */
    [[nodiscard]] virtual WebNavigationState GetNavigationState() const = 0;

    /**
     * @brief Set the bridge for top-level policy decisions and result notifications.
     * @param policy Synchronous policy function.
     * @param observer Navigation milestone receiver.
     */
    virtual void SetNavigationCallbacks(NavigationPolicy policy, NavigationObserver observer) = 0;

    /**
     * @brief Execute script in the top-level document and deliver its JSON result.
     * @param script Borrowed UTF-8 JavaScript, copied when accepted.
     * @param callback Completion on the browser's UI thread.
     * @return True when the browser accepted the execution request.
     */
    virtual bool EvaluateJavaScript(std::string_view script, ScriptCallback callback) = 0;

    /**
     * @brief Move native keyboard focus into the browser.
     */
    virtual void Focus() = 0;

    /**
     * @brief Leave browser focus when the UI scene changes its focused element.
     */
    virtual void Blur() {
    }

    /**
     * @brief Forward a localized pointer event to a scene-backed browser.
     * @param event Pointer coordinates relative to the browser viewport.
     * @param viewport Untransformed layout size in logical pixels.
     * @return True when the browser handled the event.
     */
    virtual bool HandlePointer(const PointerEvent& event, SkSize viewport) {
        static_cast<void>(event);
        static_cast<void>(viewport);
        return false;
    }

    /**
     * @brief Clear native hover after the pointer exits the hosted viewport.
     */
    virtual void LeavePointer() noexcept {
    }

    /**
     * @brief Send a physical key to an in-scene browser.
     * @param event Native key event before editing-command translation.
     * @return True when the browser consumed it.
     */
    virtual bool HandleKey(const KeyEvent& event) {
        static_cast<void>(event);
        return false;
    }

    /**
     * @brief Send a platform text-input event to the focused page editor.
     * @param event Committed text, preedit change, or edit operation.
     * @return True when the browser handled the event.
     */
    virtual bool HandleTextInput(const TextInputEvent& event) {
        static_cast<void>(event);
        return false;
    }

    /**
     * @brief Clear unfinished composition while preserving browser focus.
     */
    virtual void CancelTextComposition() noexcept {
    }

    /**
     * @brief Read the editable page's context for the window input method.
     * @param query Information needed by the caller.
     * @return The editor state in browser-local coordinates.
     */
    [[nodiscard]] virtual TextInputState QueryTextInputState(TextInputQuery query) const;

    /**
     * @brief Notify the window when the page changes the native input context.
     * @param callback UI-thread notification for the current browser registration.
     */
    virtual void SetInputStateObserver(std::function<void()> callback) {
        static_cast<void>(callback);
    }

    /**
     * @brief Report that the owning scene can receive desktop keyboard focus.
     * @param focused True when the native window has keyboard focus.
     */
    virtual void SetWindowKeyboardFocused(bool focused) {
        static_cast<void>(focused);
    }

    /**
     * @brief Report whether the browser participates in Skia scene drawing.
     * @return True for a browser that exports frames to this window.
     */
    [[nodiscard]] virtual bool ComposesInScene() const noexcept {
        return false;
    }

    /**
     * @brief Notify the element when a new page frame is ready to import.
     * @param invalidate Callback on the owning UI thread.
     */
    virtual void SetSceneInvalidator(std::function<void()> invalidate) {
        static_cast<void>(invalidate);
    }

    /**
     * @brief Prepare the current image with the native window context bound.
     * @param canvas Window canvas, before tile recording starts.
     * @return Image safe to cache and draw in the current scene.
     */
    [[nodiscard]] virtual sk_sp<SkImage> PrepareScene(SkCanvas& canvas);

    /**
     * @brief Enable native input while keeping the document and its pixels alive.
     * @param enabled True to allow native pointer and keyboard input.
     */
    virtual void SetInputEnabled(bool enabled) {
        static_cast<void>(enabled);
    }

    /**
     * @brief Apply uniform opacity when the native compositor supports it.
     * @param opacity Opacity of the entire web surface, from zero to one.
     */
    virtual void SetOpacity(float opacity) {
        static_cast<void>(opacity);
    }

    /**
     * @brief Place a passive foreground image above the page on supported compositors.
     * @param image Borrowed immutable raster image, or null to clear.
     * @param bounds Destination in browser-local logical pixels.
     */
    virtual void SetForeground(const SkImage* image, const SkRect& bounds) {
        static_cast<void>(image);
        static_cast<void>(bounds);
    }

    /**
     * @brief Return the browser's estimated progress for its current navigation.
     * @return Fraction from zero to one, or empty when the backend has no estimate.
     */
    [[nodiscard]] virtual std::optional<double> GetLoadProgress() const noexcept {
        return {};
    }
};

}

#endif
