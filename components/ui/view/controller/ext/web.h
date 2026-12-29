/**
 * @file web.h
 * @brief Declares a native browser element for XML and C++ layouts.
 */

#ifndef NXR_UI_VIEW_CONTROLLER_ADVANCED_WEB_H
#define NXR_UI_VIEW_CONTROLLER_ADVANCED_WEB_H

#include "../../base/element.h"
#include "../../../backend/native-web-view.h"
#include "web-navigation-delegate.h"

#include "include/core/SkImage.h"

namespace XOS::UI {

/**
 * @brief Places a platform web browser in a Yoga layout alongside Skia controls.
 */
class WebView final : public Element {
public:

    /**
     * @brief Receives an owned JSON result or a native error on the UI thread.
     */
    using ScriptCallback = Detail::NativeWebView::ScriptCallback;

    /**
     * @brief Describes initialization of the native browser on this host.
     */
    enum class Status {
        /**
         * @brief The element has no browser attached to a window yet.
         */
        DETACHED,

        /**
         * @brief The platform is creating the browser asynchronously.
         */
        STARTING,

        /**
         * @brief The browser can receive documents and input.
         */
        READY,

        /**
         * @brief The window or runtime cannot provide a browser.
         */
        UNAVAILABLE,
    };

    /**
     * @brief Accept a source URL or inline HTML in addition to ordinary element properties.
     * @param name Declarative property name.
     * @param value UTF-8 attribute value.
     * @return True when the attribute is valid.
     */
    bool SetAttribute(std::string_view name, std::string_view value) override;

    /**
     * @brief Load an HTTP(S) page or clear the browser with about:blank.
     * @param url UTF-8 browser address.
     * @return False for an unsupported scheme, missing authority or unescaped ASCII whitespace.
     */
    [[nodiscard]] bool SetUrl(std::string_view url);

    /**
     * @brief Display an application-supplied UTF-8 HTML document.
     * @param html Borrowed HTML copied before returning.
     */
    void SetHtml(std::string_view html);

    /**
     * @brief Set an explicit user agent for subsequent navigation.
     * @param agent Printable ASCII user agent, or empty to restore the platform value.
     * @return True when the override was accepted or saved for startup.
     */
    [[nodiscard]] bool SetCustomUserAgent(std::string_view agent);

    /**
     * @brief Read the application-supplied override without querying the current document.
     * @return Borrowed configured user agent, empty for the platform default.
     */
    [[nodiscard]] std::string_view GetCustomUserAgent() const noexcept;

    /**
     * @brief Reload the active document with the current browser configuration.
     * @return True when the native browser accepted the reload.
     */
    [[nodiscard]] bool Reload();

    /**
     * @brief Cancel a source waiting to load or stop the native browser's current load.
     * @return True when a pending source was cancelled or the browser accepted the command.
     */
    [[nodiscard]] bool StopLoading();

    /**
     * @brief Navigate to the previous session history entry when available.
     * @return True when the browser accepted the history action.
     */
    [[nodiscard]] bool GoBack();

    /**
     * @brief Navigate to the next session history entry when available.
     * @return True when the browser accepted the history action.
     */
    [[nodiscard]] bool GoForward();

    /**
     * @brief Inspect the active URL, title, loading and navigation capabilities.
     * @return Owned snapshot, empty before the browser is ready.
     */
    [[nodiscard]] WebNavigationState GetNavigationState() const;

    /**
     * @brief Set an application-owned navigation delegate that receives policy and lifecycle calls.
     * @param delegate Weak delegate registration, or empty to restore default policy.
     */
    void SetNavigationDelegate(std::weak_ptr<WebNavigationDelegate> delegate) noexcept;

    /**
     * @brief Evaluate application-supplied script in the top-level page.
     * @param script UTF-8 JavaScript copied by the browser when accepted.
     * @param callback Function receiving a JSON-encoded result or an error.
     * @return True when the request was accepted and may complete asynchronously.
     */
    [[nodiscard]] bool EvaluateJavaScript(std::string_view script, ScriptCallback callback);

    /**
     * @brief Inspect native browser availability.
     * @return Current browser initialization status.
     */
    [[nodiscard]] Status GetStatus() const noexcept;

    /**
     * @brief Read the platform's progress estimate for the active page.
     * @return Fraction from zero to one, or empty if there is no estimate.
     */
    [[nodiscard]] std::optional<double> GetLoadProgress() const noexcept;

    /**
     * @brief Composite a passive Skia image on the browser's foreground layer.
     * @param image Immutable raster content, or null to clear the foreground.
     * @param bounds Image destination in WebView-local logical pixels.
     */
    void SetForegroundImage(sk_sp<SkImage> image, const SkRect& bounds);

    /**
     * @brief Mirror a later, untransformed sibling above the native browser.
     * The sibling stays in the host tree for layout, hit testing and keyboard focus.
     * Use a layered window for WebView2. Pass null to remove the overlay.
     * @param element Element receiving the operation.
     */
    void SetForegroundElement(const std::shared_ptr<Element>& element);

private:

    friend class ElementHost;

    /**
     * @brief Register this browser with the current host, independently of Skia painting.
     * @param timestamp Current native frame time.
     * @return False because the browser drives its own page updates.
     */
    bool OnFrame(Window::Clock::time_point timestamp) override;

    /**
     * @brief Read the host at the root of the current element tree.
     * @return Borrowed host, or null while detached.
     */
    [[nodiscard]] ElementHost* GetHost() const noexcept;

    /**
     * @brief Update the native browser after Yoga and scroll positions have settled.
     * @param window Owning desktop window.
     * @param canvas Bound Skia window destination used to prepare browser images.
     * @param bounds Complete browser viewport in logical window coordinates.
     * @param clip Visible browser rectangle in logical window coordinates.
     * @param scale Window pixel scale.
     */
    void Synchronize(
        Window&       window,
        SkCanvas&     canvas,
        const SkRect& bounds,
        const SkRect& clip,
        float         scale);

    /**
     * @brief Draw a browser frame and foreground in the element's local paint order.
     * @param canvas Destination, which may be a tile recorder.
     * @param bounds Local content bounds.
     */
    void OnDraw(SkCanvas& canvas, const SkRect& bounds) override;

    /**
     * @brief Install generation-checked navigation callbacks for the current browser instance.
     */
    void BindNavigationCallbacks();

    /**
     * @brief Send a command while retaining the browser through reentrant platform callbacks.
     * @param command Requested platform operation.
     * @return True if the current native browser accepted the command.
     */
    [[nodiscard]] bool Perform(Detail::NativeWebView::Command command);

    /**
     * @brief Close this host's browser and ignore any completion from that instance.
     * @param host Host releasing its registration.
     */
    void Detach(ElementHost& host) noexcept;

    /**
     * @brief Allow the browser to participate in the host's focus traversal once ready.
     * @return True when native keyboard focus can be moved to this browser.
     */
    [[nodiscard]] bool AcceptsFocus() const noexcept override;

    /**
     * @brief Enter the native browser when the scene gives this element keyboard focus.
     * @param focused True on focus entry.
     */
    void OnFocusChanged(bool focused) override;

    /**
     * @brief Offer the native key to the current page.
     * @param event Key event before toolkit translation.
     * @return True when the browser handled it.
     */
    bool OnKeyInput(const KeyEvent& event) override;

    /**
     * @brief Deliver a platform composition or edit event to the active page.
     * @param event Native editing event.
     * @return True if accepted by the browser's focused editor.
     */
    bool OnTextInput(const TextInputEvent& event) override;

    /**
     * @brief Cancel browser preedit without changing the logical focus target.
     */
    void CancelTextComposition() noexcept override;

    /**
     * @brief Read the page editor's full native context in browser-local coordinates.
     * @return Current page editor state or a disabled context.
     */
    [[nodiscard]] TextInputState GetTextInputState() const override;

    /**
     * @brief Read just the requested parts of the page editor context.
     * @param query Information required by the platform adapter.
     * @return Current page editor state or a disabled context.
     */
    [[nodiscard]] TextInputState QueryTextInputState(TextInputQuery query) const override;

    /**
     * @brief Deliver scene pointer input to the active browser.
     * @param event Pointer event localized to this element.
     * @return True when the browser consumed the input.
     */
    bool OnPointer(const PointerEvent& event) override;

    /**
     * @brief Forward an uncancelled context-menu gesture to a routed native browser.
     * @param point Gesture location in local logical pixels.
     * @return True when the browser handled it.
     */
    bool OnContextMenu(SkPoint point) override;

    /**
     * @brief Clear hover in the native browser after the pointer leaves this element.
     */
    void OnPointerLeave() noexcept override;

    /**
     * @brief Host whose registry tracks this browser, valid until its detach notification.
     */
    ElementHost* registered_host_ = nullptr;

    /**
     * @brief Attached native browser instance.
     */
    std::shared_ptr<Detail::NativeWebView> native_;

    /**
     * @brief Latest image prepared on the window's bound rendering context.
     */
    sk_sp<SkImage> scene_image_;

    /**
     * @brief Logical size of the retained frame before any later resize or DPI change.
     */
    SkSize scene_size_ = SkSize::MakeEmpty();

    /**
     * @brief Optional passive Skia overlay composited over the browser by the platform.
     */
    sk_sp<SkImage> foreground_;

    /**
     * @brief UI subtree composited above native browser content.
     */
    std::weak_ptr<Element> foreground_element_;

    /**
     * @brief Version of the overlay used to reject stale snapshots.
     */
    std::uint64_t foreground_revision_ = 0;

    /**
     * @brief Device scale used to rasterize the foreground overlay.
     */
    float foreground_scale_ = 0;

    /**
     * @brief Destination of the overlay in browser-local logical pixels.
     */
    SkRect foreground_bounds_ = SkRect::MakeEmpty();

    /**
     * @brief True when a new adapter or foreground image needs to be synchronized.
     */
    bool foreground_pending_ = false;

    /**
     * @brief Latest requested URL or literal HTML.
     */
    std::string content_ = "about:blank";

    /**
     * @brief Optional user agent override applied before loading a document.
     */
    std::string custom_user_agent_;

    /**
     * @brief Application-owned navigation policy and notification target.
     */
    std::weak_ptr<WebNavigationDelegate> navigation_delegate_;

    /**
     * @brief True when content_ is a literal HTML document.
     */
    bool html_ = false;

    /**
     * @brief True when the requested document still needs to reach the native browser.
     */
    bool document_pending_ = true;

    /**
     * @brief Registration generation used to reject obsolete asynchronous completions.
     */
    std::uint64_t generation_ = 0;

    /**
     * @brief Browser initialization status for this registration.
     */
    Status status_ = Status::DETACHED;
};

}

#endif
