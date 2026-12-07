/**
 * @file native-web-view.h
 * @brief Defines the platform browser embedded in a desktop window.
 */

#ifndef NXR_UI_PLATFORM_NATIVE_WEB_VIEW_H
#define NXR_UI_PLATFORM_NATIVE_WEB_VIEW_H

#include "web-navigation-state.h"

#include "include/core/SkRect.h"

#include <functional>
#include <optional>
#include <string_view>

class SkImage;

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
     * @return True when the initialized browser accepted it.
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
