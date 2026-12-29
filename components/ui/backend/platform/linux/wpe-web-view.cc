/**
 * @file wpe-web-view.cc
 * @brief Embeds an offscreen WPE browser in either native Linux scene.
 */

#include "wpe-web-view.h"

#if defined(NXR_UI_WPE)
#include "wpe-frame.h"
#include "wpe-input-context.h"
#include "wpe-platform.h"
#include "../../key-event.h"
#include "../../pointer-event.h"

#include "include/core/SkCanvas.h"
#include "include/gpu/ganesh/GrDirectContext.h"

#include <algorithm>
#include <bitset>
#include <cmath>
#include <utility>

#include <linux/input-event-codes.h>
#include <wpe/webkit.h>
#endif

namespace XOS::UI::Detail {

#if defined(NXR_UI_WPE)
namespace {

/**
 * @brief Provide a valid UTF-8 string view for WPE's nullable string properties.
 * @param value Borrowed C string.
 * @return Empty view for a null property.
 */
std::string_view String(const char* value) {
    return value ? std::string_view(value) : std::string_view{};
}

/**
 * @brief Hosts one WPE browser and the latest stable image of its scene.
 */
class WpeWebView final : public NativeWebView, public std::enable_shared_from_this<WpeWebView> {
public:

    /**
     * @brief Create the web process and connect its exported frames to the scene.
     * @param graphics Window EGL display, or EGL_NO_DISPLAY for CPU rendering.
     * @return True when WebKit provided a usable viewport.
     */
    bool Start(EGLDisplay graphics) {
        auto* display = CreateWpeDisplay(graphics);
        if (!display) {
            return false;
        }
        browser_ = WEBKIT_WEB_VIEW(g_object_new(WEBKIT_TYPE_WEB_VIEW, "display", display, nullptr));
        g_object_unref(display);
        view_ = webkit_web_view_get_wpe_view(browser_);
        if (!view_) {
            return false;
        }
        if (!wpe_view_get_toplevel(view_)) {
            auto* toplevel = wpe_display_create_toplevel(wpe_view_get_display(view_), 1);
            if (!toplevel) {
                return false;
            }
            wpe_view_set_toplevel(view_, toplevel);
            g_object_unref(toplevel);
        }
        wpe_view_set_visible(view_, FALSE);
        BindWpeFrames(
            view_,
            [](void* self, WPEBuffer* buffer) {
                static_cast<WpeWebView*>(self)->ReceiveFrame(buffer);
            },
            this);
        input_ = CreateWpeInputContext(browser_);
        WebKitColor transparent{0, 0, 0, 0};
        webkit_web_view_set_background_color(browser_, &transparent);
        g_signal_connect(browser_, "decide-policy", G_CALLBACK(OnDecision), this);
        g_signal_connect(browser_, "load-changed", G_CALLBACK(OnLoadChanged), this);
        g_signal_connect(browser_, "load-failed", G_CALLBACK(OnLoadFailed), this);
        return true;
    }

    /**
     * @brief Cancel browser callbacks and retire the frame stream on its owning thread.
     */
    ~WpeWebView() override {
        if (browser_) {
            g_signal_handlers_disconnect_by_data(browser_, this);
        }
        if (view_) {
            BindWpeFrames(view_, nullptr, nullptr);
            wpe_view_set_visible(view_, FALSE);
            DropPendingFrame();
        }
        if (input_) {
            ObserveWpeInput(input_, {});
        }
        g_cancellable_cancel(script_cancel_);
        g_object_unref(script_cancel_);
        g_clear_object(&browser_);
        g_clear_object(&input_);
    }

    /**
     * @brief Resize the CSS viewport and map or suspend its compositor.
     * @param bounds Browser-local logical viewport.
     * @param clip Visible region in the desktop window.
     * @param scale Number of device pixels per logical pixel.
     */
    void Place(const SkRect& bounds, const SkRect& clip, float scale) override {
        const bool visible = !bounds.isEmpty() && !clip.isEmpty();
        if (visible) {
            const int width = static_cast<int>(std::clamp(std::ceil(bounds.width()), 1.f, 32768.f));
            const int height =
                static_cast<int>(std::clamp(std::ceil(bounds.height()), 1.f, 32768.f));
            const auto size = SkISize::Make(width, height);
            if (size_ != size || scale_ != scale) {
                auto*      toplevel = wpe_view_get_toplevel(view_);
                const bool rescale  = scale_ != scale;
                size_               = size;
                scale_              = scale;
                if (rescale) {
                    wpe_toplevel_scale_changed(toplevel, scale);
                }
                wpe_toplevel_resized(toplevel, width, height);
                wpe_view_resized(view_, width, height);
            }
        }
        if (visible_ != visible) {
            visible_ = visible;
            wpe_view_set_visible(view_, visible);
            UpdateFocus();
            if (!visible) {
                DropPendingFrame();
            }
        }
    }

    /**
     * @brief Submit literal HTML or a URL to WebKit.
     * @param content Document content to copy before returning.
     * @param html True for application-provided markup.
     */
    void Navigate(std::string_view content, bool html) override {
        content_ = content;
        html_    = html;
        if (html_) {
            webkit_web_view_load_html(browser_, content_.c_str(), nullptr);
        } else {
            webkit_web_view_load_uri(browser_, content_.c_str());
        }
    }

    /**
     * @brief Set the request identity for subsequent navigation.
     * @param value UTF-8 custom identity, or empty to restore WebKit's default.
     * @return True when the override was applied.
     */
    bool SetUserAgent(std::string_view value) override {
        const std::string agent(value);
        webkit_settings_set_user_agent(
            webkit_web_view_get_settings(browser_), agent.empty() ? nullptr : agent.c_str());
        return true;
    }

    /**
     * @brief Run one of the shared browser navigation commands.
     * @param command Requested operation.
     * @return True when the browser accepted it.
     */
    bool Perform(Command command) override {
        switch (command) {
        case Command::RELOAD:
            if (html_ && String(webkit_web_view_get_uri(browser_)) == "about:blank") {
                webkit_web_view_load_html(browser_, content_.c_str(), nullptr);
            } else {
                webkit_web_view_reload(browser_);
            }
            return true;
        case Command::STOP: webkit_web_view_stop_loading(browser_); return true;
        case Command::BACK:
            if (webkit_web_view_can_go_back(browser_)) {
                webkit_web_view_go_back(browser_);
                return true;
            }
            return false;
        case Command::FORWARD:
            if (webkit_web_view_can_go_forward(browser_)) {
                webkit_web_view_go_forward(browser_);
                return true;
            }
            return false;
        }
        return false;
    }

    /**
     * @brief Snapshot navigation information without exposing WebKit-owned storage.
     * @return Owned state of the active page.
     */
    WebNavigationState GetNavigationState() const override {
        return {
            std::string(String(webkit_web_view_get_uri(browser_))),
            std::string(String(webkit_web_view_get_title(browser_))),
            webkit_web_view_is_loading(browser_) != FALSE,
            webkit_web_view_can_go_back(browser_) != FALSE,
            webkit_web_view_can_go_forward(browser_) != FALSE};
    }

    /**
     * @brief Replace the navigation policy and observer callbacks.
     * @param policy Permission callback.
     * @param observer Lifecycle observer.
     */
    void SetNavigationCallbacks(NavigationPolicy policy, NavigationObserver observer) override {
        policy_   = std::move(policy);
        observer_ = std::move(observer);
    }

    /**
     * @brief Run JavaScript and return its result through the shared JSON interface.
     * @param script JavaScript source consumed by WebKit during this call.
     * @param callback Completion returning the result or error.
     * @return True when the evaluation request was queued.
     */
    bool EvaluateJavaScript(std::string_view script, ScriptCallback callback) override {
        webkit_web_view_evaluate_javascript(
            browser_,
            script.data(),
            static_cast<gssize>(script.size()),
            nullptr,
            nullptr,
            script_cancel_,
            CompleteScript,
            new ScriptCallback(std::move(callback)));
        return true;
    }

    /**
     * @brief Give the mapped WPE viewport logical focus.
     */
    void Focus() override {
        focused_ = true;
        UpdateFocus();
    }

    /**
     * @brief Remove focus as the scene moves it to another element.
     */
    void Blur() override {
        focused_ = false;
        UpdateFocus();
    }

    /**
     * @brief Enable event delivery and revoke browser focus on disable.
     * @param enabled True when the WebView accepts input.
     */
    void SetInputEnabled(bool enabled) override {
        enabled_ = enabled;
        UpdateFocus();
    }

    /**
     * @brief Preserve logical focus while the native window deactivates.
     * @param focused True when the host owns native keyboard focus.
     */
    void SetWindowKeyboardFocused(bool focused) override {
        window_focused_ = focused;
        UpdateFocus();
    }

    /**
     * @brief Deliver a native press or release to WebKit with its physical identity.
     * @param key Native XKB event from the host.
     * @return True when the WPE scene owns editing and DOM handling of the key.
     */
    bool HandleKey(const KeyEvent& key) override {
        if (!browser_focused_ || !key.code_ || key.code_ >= held_keys_.size()) {
            return false;
        }

        /*
         * Ignore releases for keys intercepted by the native input method or another component.
         */
        if (!key.pressed_ && !held_keys_.test(key.code_)) {
            return true;
        }
        const unsigned modifiers = (key.shift_ ? WPE_MODIFIER_KEYBOARD_SHIFT : 0) |
                                   (key.control_ ? WPE_MODIFIER_KEYBOARD_CONTROL : 0) |
                                   (key.alt_ ? WPE_MODIFIER_KEYBOARD_ALT : 0) |
                                   (key.super_ ? WPE_MODIFIER_KEYBOARD_META : 0) |
                                   (key.caps_lock_ ? WPE_MODIFIER_KEYBOARD_CAPS_LOCK : 0);
        const auto time =
            key.time_ms_ ? key.time_ms_ : static_cast<guint32>(g_get_monotonic_time() / 1000);
        auto* event = wpe_event_keyboard_new(
            key.pressed_ ? WPE_EVENT_KEYBOARD_KEY_DOWN : WPE_EVENT_KEYBOARD_KEY_UP,
            view_,
            WPE_INPUT_SOURCE_KEYBOARD,
            time,
            static_cast<WPEModifiers>(modifiers),
            key.code_,
            key.symbol_);
        if (!event) {
            return false;
        }
        held_keys_.set(key.code_, key.pressed_);
        wpe_view_event(view_, event);
        wpe_event_unref(event);
        return true;
    }

    /**
     * @brief Apply an input-method edit through WebKit's native editor.
     * @param event Edit or composition update.
     * @return True when the currently focused browser accepted the edit.
     */
    bool HandleTextInput(const TextInputEvent& event) override {
        return browser_focused_ && ApplyWpeInput(input_, event);
    }

    /**
     * @brief Forget the preedit of a retired native input session.
     */
    void CancelTextComposition() noexcept override {
        CancelWpeInput(input_);
    }

    /**
     * @brief Provide candidate geometry and context from the focused web editor.
     * @param query Required part of the native input snapshot.
     * @return Disabled state when the WPE viewport is inactive.
     */
    TextInputState QueryTextInputState(TextInputQuery query) const override {
        return browser_focused_ ? QueryWpeInput(input_, query) : TextInputState{};
    }

    /**
     * @brief Update the platform input method when WebKit changes its editor snapshot.
     * @param callback Observer for the current scene registration.
     */
    void SetInputStateObserver(std::function<void()> callback) override {
        ObserveWpeInput(input_, std::move(callback));
    }

    /**
     * @brief Convert scene-local pointer actions to WPE events.
     * @param event Event in logical viewport coordinates.
     * @param viewport Layout size, already reflected in WPE's local coordinates.
     * @return True when WPE received the event.
     */
    bool HandlePointer(const PointerEvent& event, SkSize viewport) override {
        static_cast<void>(viewport);
        if (!visible_ || !enabled_) {
            return false;
        }
        const auto time = static_cast<guint32>(g_get_monotonic_time() / 1000);
        const auto modifiers =
            pressed_ ? WPE_MODIFIER_POINTER_BUTTON1 : static_cast<WPEModifiers>(0);
        WPEEvent* native = nullptr;
        switch (event.type_) {
        case PointerEvent::Type::CONTEXT_MENU: {
            /*
             * The desktop host routes one context gesture. WebKit expects a right-button pair.
             */
            auto* down = wpe_event_pointer_button_new(
                WPE_EVENT_POINTER_DOWN,
                view_,
                WPE_INPUT_SOURCE_MOUSE,
                time,
                static_cast<WPEModifiers>(modifiers | WPE_MODIFIER_POINTER_BUTTON3),
                3,
                event.x_,
                event.y_,
                1);
            if (!down) {
                return false;
            }
            wpe_view_event(view_, down);
            wpe_event_unref(down);
            native = wpe_event_pointer_button_new(
                WPE_EVENT_POINTER_UP,
                view_,
                WPE_INPUT_SOURCE_MOUSE,
                time,
                modifiers,
                3,
                event.x_,
                event.y_,
                1);
            break;
        }
        case PointerEvent::Type::DOWN:
            pressed_ = true;
            native   = wpe_event_pointer_button_new(
                WPE_EVENT_POINTER_DOWN,
                view_,
                WPE_INPUT_SOURCE_MOUSE,
                time,
                WPE_MODIFIER_POINTER_BUTTON1,
                1,
                event.x_,
                event.y_,
                1);
            break;
        case PointerEvent::Type::UP:
        case PointerEvent::Type::CANCEL: {
            if (!std::exchange(pressed_, false)) {
                return false;
            }
            const bool cancelled = event.type_ == PointerEvent::Type::CANCEL;
            native               = wpe_event_pointer_button_new(
                WPE_EVENT_POINTER_UP,
                view_,
                WPE_INPUT_SOURCE_MOUSE,
                time,
                static_cast<WPEModifiers>(0),
                1,
                cancelled ? -1.f : event.x_,
                cancelled ? -1.f : event.y_,
                0);
            break;
        }
        case PointerEvent::Type::MOVE:
            native = wpe_event_pointer_move_new(
                WPE_EVENT_POINTER_MOVE,
                view_,
                WPE_INPUT_SOURCE_MOUSE,
                time,
                modifiers,
                event.x_,
                event.y_,
                0,
                0);
            break;
        case PointerEvent::Type::SCROLL:
            native = wpe_event_scroll_new(
                view_,
                WPE_INPUT_SOURCE_MOUSE,
                time,
                modifiers,
                event.scroll_x_,
                event.scroll_y_,
                TRUE,
                FALSE,
                event.x_,
                event.y_);
            break;
        }
        if (!native) {
            return false;
        }
        wpe_view_event(view_, native);
        wpe_event_unref(native);
        return true;
    }

    /**
     * @brief Participate in the same Skia scene as ordinary UI elements.
     * @return True.
     */
    bool ComposesInScene() const noexcept override {
        return true;
    }

    /**
     * @brief Store the callback that wakes the window for incoming page content.
     * @param invalidate Callback owned by the element's current registration.
     */
    void SetSceneInvalidator(std::function<void()> invalidate) override {
        invalidate_ = std::move(invalidate);
    }

    /**
     * @brief Import the next page image before the scene records any tiles.
     * @param canvas Current window destination.
     * @return Latest image valid in this rendering context.
     */
    sk_sp<SkImage> PrepareScene(SkCanvas& canvas) override {
        const auto* gpu     = GrAsDirectContext(canvas.recordingContext());
        const auto  context = gpu ? gpu->directContextID() : GrDirectContext::DirectContextID{};
        if (image_ && image_->isTextureBacked() && context != image_context_) {
            image_.reset();
        }

        /*
         * A queued export may precede Place, or arrive late from the web process. Acknowledge
         * obsolete buffers before doing a shared-memory copy or importing a DMA-BUF.
         */
        if (pending_ && !MatchesViewport(pending_)) {
            DropPendingFrame();
        }
        if (auto* buffer = std::exchange(pending_, nullptr)) {
            if (auto image = ConsumeWpeFrame(canvas, view_, buffer)) {
                image_         = std::move(image);
                image_context_ = context;
            }
            g_object_unref(buffer);
        }
        return image_;
    }

    /**
     * @brief Read WebKit's current page load estimate.
     * @return Estimated fraction from zero to one.
     */
    std::optional<double> GetLoadProgress() const noexcept override {
        return webkit_web_view_get_estimated_load_progress(browser_);
    }

private:

    /**
     * @brief Synchronize WPE focus with visibility, enablement and native window activation.
     */
    void UpdateFocus() {
        const bool focused = focused_ && window_focused_ && visible_ && enabled_;
        if (browser_focused_ == focused) {
            return;
        }
        browser_focused_ = focused;
        auto* toplevel   = wpe_view_get_toplevel(view_);

        /*
         * WebCore requires both active toplevel state and view focus for document focus.
         */
        if (focused) {
            wpe_toplevel_state_changed(toplevel, WPE_TOPLEVEL_STATE_ACTIVE);
            wpe_view_focus_in(view_);
        } else {
            held_keys_.reset();
            CancelWpeInput(input_);
            wpe_view_focus_out(view_);
            wpe_toplevel_state_changed(toplevel, WPE_TOPLEVEL_STATE_NONE);
        }
    }

    /**
     * @brief Convert a completed JavaScript value to JSON before releasing native objects.
     * @param object Native WebKit browser.
     * @param result Completed async operation.
     * @param data Owned portable callback.
     */
    static void CompleteScript(GObject* object, GAsyncResult* result, gpointer data) {
        const std::unique_ptr<ScriptCallback> callback(static_cast<ScriptCallback*>(data));
        GError*                               error = nullptr;
        auto*                                 value =
            webkit_web_view_evaluate_javascript_finish(WEBKIT_WEB_VIEW(object), result, &error);
        std::optional<std::string> json;
        std::string                message;
        if (value) {
            char* encoded = jsc_value_to_json(value, 0);
            if (encoded) {
                json = encoded;
                g_free(encoded);
            } else if (jsc_value_is_undefined(value)) {
                json = "null";
            } else {
                message = "JavaScript returned a value that cannot be encoded as JSON";
            }
            g_object_unref(value);
        } else {
            message = error ? error->message : "WebKit could not evaluate JavaScript";
        }
        g_clear_error(&error);
        try {
            (*callback)(std::move(json), std::move(message));
        } catch (...) {
            /*
             * Application callbacks cannot unwind through the GLib dispatch stack.
             */
        }
    }

    /**
     * @brief Consult the application's navigation policy before WebKit commits a request.
     * @param browser Browser requesting navigation.
     * @param decision Pending policy decision.
     * @param type Kind of decision WebKit is asking for.
     * @param data Borrowed platform adapter.
     * @return True when the decision was explicitly resolved.
     */
    static gboolean OnDecision(
        WebKitWebView*           browser,
        WebKitPolicyDecision*    decision,
        WebKitPolicyDecisionType type,
        gpointer                 data) {
        static_cast<void>(browser);
        auto self = static_cast<WpeWebView*>(data)->shared_from_this();
        if (type != WEBKIT_POLICY_DECISION_TYPE_NAVIGATION_ACTION || !self->policy_) {
            return FALSE;
        }
        auto* action = webkit_navigation_policy_decision_get_navigation_action(
            WEBKIT_NAVIGATION_POLICY_DECISION(decision));
        const auto policy = self->policy_;
        try {
            if (policy(String(
                    webkit_uri_request_get_uri(webkit_navigation_action_get_request(action))))) {
                return FALSE;
            }
        } catch (...) {
            /*
             * A failing application policy must not permit the navigation.
             */
        }
        webkit_policy_decision_ignore(decision);
        return TRUE;
    }

    /**
     * @brief Translate successful load changes to portable navigation milestones.
     * @param browser Browser reporting progress.
     * @param phase WebKit load event.
     * @param data Borrowed platform adapter.
     */
    static void OnLoadChanged(WebKitWebView* browser, WebKitLoadEvent phase, gpointer data) {
        auto self = static_cast<WpeWebView*>(data)->shared_from_this();
        if (phase == WEBKIT_LOAD_STARTED) {
            self->load_failed_ = false;
            self->Observe(
                WebNavigationPhase::STARTED, String(webkit_web_view_get_uri(browser)), {});
        } else if (phase == WEBKIT_LOAD_FINISHED && !self->load_failed_) {
            self->Observe(
                WebNavigationPhase::FINISHED, String(webkit_web_view_get_uri(browser)), {});
        }
    }

    /**
     * @brief Report a failed navigation before WebKit emits its final load event.
     * @param browser Browser reporting failure.
     * @param phase Load milestone at which the failure occurred.
     * @param uri Failing request address.
     * @param error Native WebKit error.
     * @param data Borrowed platform adapter.
     * @return False to let WebKit handle its built-in failure UI.
     */
    static gboolean OnLoadFailed(
        WebKitWebView*  browser,
        WebKitLoadEvent phase,
        const char*     uri,
        GError*         error,
        gpointer        data) {
        static_cast<void>(browser);
        static_cast<void>(phase);
        auto self          = static_cast<WpeWebView*>(data)->shared_from_this();
        self->load_failed_ = true;
        self->Observe(WebNavigationPhase::FAILED, String(uri), error ? String(error->message) : "");
        return FALSE;
    }

    /**
     * @brief Report a navigation milestone without unwinding through GLib.
     * @param phase Portable load event.
     * @param uri Current or failed document address.
     * @param error Optional error text.
     */
    void Observe(WebNavigationPhase phase, std::string_view uri, std::string_view error) {
        try {
            if (const auto callback = observer_) {
                callback(phase, uri, error);
            }
        } catch (...) {
            /*
             * The native callback boundary must not propagate application exceptions.
             */
        }
    }

    /**
     * @brief Accept either pixel rounding at fractional desktop scales.
     * @param buffer Buffer.
     * @return True if the operation succeeds.
     */
    bool MatchesViewport(WPEBuffer* buffer) const noexcept {
        const auto matches = [this](int pixels, int logical) {
            const auto extent = static_cast<double>(logical) * scale_;
            return pixels == std::floor(extent) || pixels == std::ceil(extent);
        };
        return matches(wpe_buffer_get_width(buffer), size_.width()) &&
               matches(wpe_buffer_get_height(buffer), size_.height());
    }

    /**
     * @brief Keep the latest WPE frame until the next native scene paint.
     * @param frame Borrowed exported WebKit buffer.
     */
    void ReceiveFrame(WPEBuffer* frame) {
        DropPendingFrame();
        pending_ = WPE_BUFFER(g_object_ref(frame));
        if (!visible_) {
            DropPendingFrame();
        } else if (invalidate_) {
            invalidate_();
        }
    }

    /**
     * @brief Acknowledge and release a queued frame without sampling it.
     */
    void DropPendingFrame() {
        if (auto* frame = std::exchange(pending_, nullptr)) {
            wpe_view_buffer_rendered(view_, frame);
            wpe_view_buffer_released(view_, frame);
            g_object_unref(frame);
        }
    }

    /**
     * @brief Owned WebKit browser.
     */
    WebKitWebView* browser_ = nullptr;

    /**
     * @brief Platform viewport borrowed from the browser.
     */
    WPEView* view_ = nullptr;

    /**
     * @brief Owned editor context attached to the browser.
     */
    WebKitInputMethodContext* input_ = nullptr;

    /**
     * @brief Owned frame queued for the next scene paint.
     */
    WPEBuffer* pending_ = nullptr;

    /**
     * @brief Last CSS viewport and backing scale sent to WPE.
     */
    SkISize size_ = SkISize::MakeEmpty();

    /**
     * @brief Multiplier between logical and backing coordinates.
     */
    float scale_ = 0;

    /**
     * @brief Scene image retained independently of WPE frame ownership.
     */
    sk_sp<SkImage> image_;

    /**
     * @brief Ganesh device used to create the most recent scene image.
     */
    GrDirectContext::DirectContextID image_context_;

    /**
     * @brief Cancellation for outstanding application JavaScript evaluations.
     */
    GCancellable* script_cancel_ = g_cancellable_new();

    /**
     * @brief Callback to request a scene paint.
     */
    std::function<void()> invalidate_;

    /**
     * @brief Application navigation policy.
     */
    NavigationPolicy policy_;

    /**
     * @brief Application navigation observer.
     */
    NavigationObserver observer_;

    /**
     * @brief Document contents retained to support reloading inline HTML.
     */
    std::string content_;

    /**
     * @brief Whether the requested document contains literal HTML.
     */
    bool html_ = false;

    /**
     * @brief Whether the viewport is visible in the current scene.
     */
    bool visible_ = false;

    /**
     * @brief Whether pointer events can be delivered to WPE.
     */
    bool enabled_ = true;

    /**
     * @brief Whether the element owns logical keyboard focus.
     */
    bool focused_ = false;

    /**
     * @brief Whether the desktop window owns native keyboard focus.
     */
    bool window_focused_ = true;

    /**
     * @brief Whether the viewport currently accepts browser keyboard and IME input.
     */
    bool browser_focused_ = false;

    /**
     * @brief Physical keys whose presses were delivered to this focus session.
     */
    std::bitset<KEY_CNT + 8> held_keys_;

    /**
     * @brief Whether WPE has received a primary button press.
     */
    bool pressed_ = false;

    /**
     * @brief Whether the active navigation has already reported failure.
     */
    bool load_failed_ = false;
};

}
#endif

/**
 * @brief Initialize a WPE browser for either Linux desktop backend.
 * @param ready Completion reporting a usable viewport.
 * @param graphics Active window EGL display, or EGL_NO_DISPLAY for shared-memory frames.
 * @return Native browser, or null when WPE is unavailable.
 */
std::shared_ptr<NativeWebView> CreateWpeWebView(
    NativeWebView::ReadyCallback ready,
    EGLDisplay                   graphics) {
#if defined(NXR_UI_WPE)
    const auto browser = std::make_shared<WpeWebView>();
    if (browser->Start(graphics)) {
        if (ready) {
            ready(true);
        }
        return browser;
    }
#else
    static_cast<void>(ready);
    static_cast<void>(graphics);
#endif
    return {};
}

}
