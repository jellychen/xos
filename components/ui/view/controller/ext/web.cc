/**
 * @file web.cc
 * @brief Connects WebView documents and focus to the native window browser.
 */

#include "web.h"

#include "../../../assets/assets.h"

#include "../../base/element-host.h"

#include "include/core/SkCanvas.h"
#include "include/core/SkSamplingOptions.h"
#include "include/core/SkSurface.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace XOS::UI {
namespace {

/**
 * @brief Declarative property names.
 */
constexpr char kUserAgentAttribute[] = "user-agent";
constexpr char kHtmlAttribute[]      = "html";
constexpr char kSrcAttribute[]       = "src";

/**
 * @brief Text, formats and tokens used by this implementation.
 */
constexpr char kBlankPage[]            = "about:blank";
constexpr char kHttpsPrefix[]          = "https://";
constexpr char kHttpPrefix[]           = "http://";
constexpr char kAuthorityTerminators[] = "/?#\\";

constexpr char kNavigationRequest[]  = "navigation-request";
constexpr char kNavigationStarted[]  = "navigation-started";
constexpr char kNavigationFinished[] = "navigation-finished";
constexpr char kNavigationFailed[]   = "navigation-failed";

}

/**
 * @brief Apply a declarative source or an ordinary view property.
 * @param name Attribute name.
 * @param value UTF-8 attribute value.
 * @return True when the attribute was accepted.
 */
bool WebView::SetAttribute(std::string_view name, std::string_view value) {
    if (name == kUserAgentAttribute) {
        return SetCustomUserAgent(value);
    }
    if (name == kHtmlAttribute) {
        SetHtml(value);
        return true;
    }
    return name == kSrcAttribute ? SetUrl(value) : Element::SetAttribute(name, value);
}

/**
 * @brief Assign an HTTP(S) address or the blank page.
 * @param url UTF-8 browser address.
 * @return True for a supported source URL.
 */
bool WebView::SetUrl(std::string_view url) {
    if (Assets::IsUrl(url)) {
        const auto html = Assets::ReadText(Assets::FromUtf8(url));
        if (!html) {
            return false;
        }
        SetHtml(html.GetValue());
        return true;
    }
    if (url != kBlankPage) {
        const auto schemeLength = url.starts_with(kHttpsPrefix)  ? 8u
                                  : url.starts_with(kHttpPrefix) ? 7u
                                                                 : 0u;
        if (!schemeLength || url.size() <= schemeLength ||
            std::string_view(kAuthorityTerminators).find(url[schemeLength]) !=
                std::string_view::npos ||
            std::ranges::any_of(
                url, [](unsigned char code) { return code <= 0x20 || code == 0x7f; })) {
            return false;
        }
    }
    content_          = url;
    html_             = false;
    document_pending_ = true;
    Invalidate();
    return true;
}

/**
 * @brief Assign an application-supplied HTML document.
 * @param html Borrowed UTF-8 HTML.
 */
void WebView::SetHtml(std::string_view html) {
    content_          = html;
    html_             = true;
    document_pending_ = true;
    Invalidate();
}

/**
 * @brief Apply a printable HTTP user agent to subsequent requests.
 * @param agent Printable ASCII override, or empty for the native identity.
 * @return True if the value was accepted.
 */
bool WebView::SetCustomUserAgent(std::string_view agent) {
    if (std::ranges::any_of(agent, [](unsigned char code) { return code < 0x20 || code > 0x7e; })) {
        return false;
    }
    if (const auto browser = native_; browser && !browser->SetUserAgent(agent)) {
        return false;
    }
    custom_user_agent_ = agent;
    return true;
}

/**
 * @brief Read the requested user agent override.
 * @return Borrowed string set by the application, or empty for the platform default.
 */
std::string_view WebView::GetCustomUserAgent() const noexcept {
    return custom_user_agent_;
}

/**
 * @brief Ask the active platform browser to reload its document.
 * @return True on native acceptance.
 */
bool WebView::Reload() {
    return Perform(Detail::NativeWebView::Command::RELOAD);
}

/**
 * @brief Cancel a pending source or stop the active platform browser.
 * @return True if a source was cancelled or the native browser accepted the stop.
 */
bool WebView::StopLoading() {
    const bool pending = std::exchange(document_pending_, false);
    const auto browser = native_;
    const bool stopped = browser && browser->Perform(Detail::NativeWebView::Command::STOP);
    return pending || stopped;
}

/**
 * @brief Move back through native browser history.
 * @return True when history contains a previous page and navigation started.
 */
bool WebView::GoBack() {
    return Perform(Detail::NativeWebView::Command::BACK);
}

/**
 * @brief Move forward through native browser history.
 * @return True when history contains a subsequent page and navigation started.
 */
bool WebView::GoForward() {
    return Perform(Detail::NativeWebView::Command::FORWARD);
}

/**
 * @brief Read the current document and navigation flags from the native browser.
 * @return Snapshot, or empty state when no browser is installed.
 */
WebNavigationState WebView::GetNavigationState() const {
    return native_ ? native_->GetNavigationState() : WebNavigationState{};
}

/**
 * @brief Install a weak application delegate without reinitializing the browser.
 * @param delegate Application-owned navigation delegate.
 */
void WebView::SetNavigationDelegate(std::weak_ptr<WebNavigationDelegate> delegate) noexcept {
    navigation_delegate_ = std::move(delegate);
}

/**
 * @brief Evaluate a script and discard results from an obsolete attachment.
 * @param script Application-supplied UTF-8 JavaScript.
 * @param callback Receiver for JSON or an evaluation error.
 * @return True when evaluation was accepted by a ready browser.
 */
bool WebView::EvaluateJavaScript(std::string_view script, ScriptCallback callback) {
    const auto browser = native_;
    if (!browser || !callback || status_ != Status::READY || script.empty() ||
        script.find('\0') != std::string_view::npos) {
        return false;
    }
    return browser->EvaluateJavaScript(
        script,
        [weak = weak_from_this(), generation = generation_, callback = std::move(callback)](
            std::optional<std::string> result, std::string error) {
            const auto element = weak.lock();
            const auto view    = std::static_pointer_cast<WebView>(element);
            if (view && view->generation_ == generation && view->registered_host_ &&
                view->GetHost() == view->registered_host_) {
                callback(std::move(result), std::move(error));
            }
        });
}

/**
 * @brief Return the initialization state of the current browser.
 * @return Status of this element's native browser.
 */
WebView::Status WebView::GetStatus() const noexcept {
    return status_;
}

/**
 * @brief Return the browser's estimate when supplied by the platform adapter.
 * @return Navigation fraction, or empty before initialization and on unsupported adapters.
 */
std::optional<double> WebView::GetLoadProgress() const noexcept {
    return native_ ? native_->GetLoadProgress() : std::nullopt;
}

/**
 * @brief Replace the passive foreground image at the next frame.
 * @param image Immutable raster content, or null to remove it.
 * @param bounds Destination in the browser's logical viewport.
 */
void WebView::SetForegroundImage(sk_sp<SkImage> image, const SkRect& bounds) {
    foreground_element_.reset();
    foreground_scale_   = 0;
    foreground_         = std::move(image);
    foreground_bounds_  = bounds;
    foreground_pending_ = true;
    Invalidate();
}

/**
 * @brief Mirror a later, untransformed sibling above the native browser.
 * The sibling stays in the host tree for layout, hit testing and keyboard focus.
 * Use a layered window for WebView2. Pass null to remove the overlay.
 * @param element Element receiving the operation.
 */
void WebView::SetForegroundElement(const std::shared_ptr<Element>& element) {
    SetForegroundImage({}, SkRect::MakeEmpty());
    if (element.get() != this) {
        foreground_element_ = element;
    }
}

/**
 * @brief Trace the source tree to its hosting window client.
 * @return Borrowed host, or null while detached.
 */
ElementHost* WebView::GetHost() const noexcept {
    const Element* root = this;
    while (root->parent_) {
        root = root->parent_;
    }
    return root->host_;
}

/**
 * @brief Register after attachment even if Yoga and the tile cache reuse existing geometry.
 * @param timestamp Current native frame time.
 * @return False because the browser drives page updates independently.
 */
bool WebView::OnFrame(Window::Clock::time_point timestamp) {
    static_cast<void>(timestamp);
    if (auto* host = GetHost(); host && host != registered_host_) {
        if (registered_host_) {
            Detach(*registered_host_);
        }
        registered_host_ = host;
        host->TrackWebView(std::static_pointer_cast<WebView>(shared_from_this()));
    }
    return false;
}

/**
 * @brief Create a browser for visible content or update its existing viewport.
 * @param window Owning native window.
 * @param canvas Bound window destination used to prepare the scene image.
 * @param bounds Entire browser viewport in logical pixels.
 * @param clip Visible portion in logical pixels.
 * @param scale Window pixel scale.
 */
void WebView::Synchronize(
    Window&       window,
    SkCanvas&     canvas,
    const SkRect& bounds,
    const SkRect& clip,
    float         scale) {
    if (status_ == Status::DETACHED && !clip.isEmpty()) {
        status_ = Status::STARTING;
        native_ = window.CreateNativeWebView(
            [weak = weak_from_this(), generation = generation_](bool ready) {
                if (const auto element = weak.lock()) {
                    auto& view = static_cast<WebView&>(*element);
                    if (view.generation_ == generation) {
                        view.status_ = ready ? Status::READY : Status::UNAVAILABLE;
                        view.Invalidate();
                    }
                }
            });
        if (!native_) {
            status_ = Status::UNAVAILABLE;
        } else {
            BindNavigationCallbacks();
            static_cast<void>(native_->SetUserAgent(custom_user_agent_));
            if (native_->ComposesInScene()) {
                native_->SetSceneInvalidator([weak = weak_from_this(), generation = generation_] {
                    if (const auto element = weak.lock()) {
                        auto& view = static_cast<WebView&>(*element);
                        if (view.generation_ == generation) {
                            view.Invalidate();
                        }
                    }
                });
                native_->SetInputStateObserver([weak = weak_from_this(), generation = generation_] {
                    if (const auto element = weak.lock()) {
                        auto& view = static_cast<WebView&>(*element);
                        if (view.generation_ == generation && view.interaction_focused_ &&
                            view.registered_host_ && view.GetHost() == view.registered_host_) {
                            view.registered_host_->window_->UpdateTextInput();
                        }
                    }
                });
            }
        }
    }
    if (status_ == Status::UNAVAILABLE) {
        native_.reset();
        scene_image_.reset();
        return;
    }
    if (native_) {
        const auto browser = native_;
        const bool scene   = browser->ComposesInScene();

        /*
         * Scene-composited browser textures already pass through Skia's enclosing groups.
         */
        browser->SetOpacity(scene ? 1.f : GetEffectiveOpacity());

        /*
         * A modal child suspends input on its owner without hiding the page.
         */
        const bool blocked = window.IsInputBlocked();
        browser->SetInputEnabled(!blocked && IsEnabled());
        if (native_ != browser || window.IsClosed()) {
            return;
        }
        if (scene) {
            browser->SetWindowKeyboardFocused(!blocked && window.HasNativeKeyboardFocus());
        }
        const auto overlay = foreground_element_.lock();
        if (!scene && overlay && overlay->GetParent() == GetParent() && overlay->IsVisible() &&
            !overlay->GetBounds().isEmpty()) {
            const auto rect     = overlay->GetBounds();
            const auto local    = rect.makeOffset(-bounds_.left(), -bounds_.top());
            const auto revision = overlay->GetPaintRevision();
            if (foreground_scale_ != scale || foreground_revision_ != revision ||
                foreground_bounds_ != local) {
                foreground_.reset();
                foreground_scale_   = 0;
                foreground_pending_ = true;
                const auto width    = std::ceil(rect.width() * scale);
                const auto height   = std::ceil(rect.height() * scale);
                if (width > 0 && height > 0 && width * height <= 16777216) {
                    auto surface = SkSurfaces::Raster(
                        SkImageInfo::MakeN32Premul(
                            static_cast<int>(width), static_cast<int>(height)));
                    if (surface) {
                        auto& layer = *surface->getCanvas();
                        layer.clear(SK_ColorTRANSPARENT);
                        layer.scale(width / rect.width(), height / rect.height());
                        layer.translate(-rect.left(), -rect.top());
                        overlay->Paint(layer);
                        if (native_ != browser || window.IsClosed()) {
                            return;
                        }
                        foreground_          = surface->makeImageSnapshot();
                        foreground_bounds_   = local;
                        foreground_revision_ = revision;
                        foreground_scale_    = scale;
                    }
                }
            }
        } else if (foreground_scale_ != 0) {
            foreground_.reset();
            foreground_scale_   = 0;
            foreground_pending_ = true;
        }
        if (foreground_pending_) {
            foreground_pending_ = false;
            browser->SetForeground(foreground_.get(), foreground_bounds_);
        }
        if (scene) {
            browser->Place(SkRect::MakeWH(bounds_.width(), bounds_.height()), clip, scale);
        } else {
            browser->Place(bounds, bounds.isEmpty() ? SkRect::MakeEmpty() : clip, scale);
        }

        /*
         * Placement can synchronously move focus and detach this browser.
         */
        if (native_ != browser || window.IsClosed()) {
            return;
        }
        if (document_pending_) {
            document_pending_ = false;
            browser->Navigate(content_, html_);
        }
        if (scene && native_ == browser) {
            auto image = browser->PrepareScene(canvas);
            if (native_ == browser && image != scene_image_) {
                scene_image_ = std::move(image);
                scene_size_  = SkSize::Make(bounds_.width(), bounds_.height());
                MarkPaintDirty();
            }
        }
    }
}

/**
 * @brief Draw the prepared page in ordinary Skia paint order.
 * @param canvas Window canvas or tile picture recorder.
 * @param bounds Local browser viewport.
 */
void WebView::OnDraw(SkCanvas& canvas, const SkRect& bounds) {
    if (scene_image_) {
        /*
         * PaintContents clips to the current viewport. Keep old pixels anchored while the
         * browser asynchronously lays out its replacement, even if the device scale changed.
         */
        const auto page = SkRect::MakeXYWH(
            bounds.left(), bounds.top(), scene_size_.width(), scene_size_.height());
        canvas.drawImageRect(scene_image_, page, SkSamplingOptions(SkFilterMode::kLinear));
    }
    if (native_ && native_->ComposesInScene() && foreground_) {
        canvas.drawImageRect(
            foreground_, foreground_bounds_, SkSamplingOptions(SkFilterMode::kLinear));
    }
}

/**
 * @brief Route native navigation through the view tree and the application delegate.
 */
void WebView::BindNavigationCallbacks() {
    const auto current = [weak = weak_from_this(), generation = generation_] {
        auto element = std::static_pointer_cast<WebView>(weak.lock());
        return element && element->generation_ == generation && element->registered_host_ &&
                       element->GetHost() == element->registered_host_
                   ? element
                   : nullptr;
    };
    native_->SetNavigationCallbacks(
        [current](std::string_view url) {
            const auto element = current();
            if (!element) {
                return false;
            }
            std::string stableUrl;
            if (element->HasEventSubscriber(kNavigationRequest)) {
                stableUrl = url;
                if (!element->EmitEvent(kNavigationRequest, WebNavigationEvent{stableUrl, {}}) ||
                    current() != element) {
                    return false;
                }
                url = stableUrl;
            }
            const auto delegate = element->navigation_delegate_.lock();
            return (!delegate || delegate->ShouldNavigate(*element, url)) && current() == element;
        },
        [current](WebNavigationPhase phase, std::string_view url, std::string_view error) {
            if (const auto element = current()) {
                const auto name     = phase == WebNavigationPhase::STARTED    ? kNavigationStarted
                                      : phase == WebNavigationPhase::FINISHED ? kNavigationFinished
                                                                              : kNavigationFailed;
                const auto delegate = element->navigation_delegate_.lock();
                if (element->HasEventSubscriber(name)) {
                    WebNavigationEvent detail{std::string(url), std::string(error)};
                    if (delegate) {
                        delegate->OnNavigation(*element, phase, detail.url_, detail.error_);
                    }
                    if (current() == element) {
                        static_cast<void>(element->EmitEvent(name, std::move(detail)));
                    }
                } else if (delegate) {
                    delegate->OnNavigation(*element, phase, url, error);
                }
            }
        });
}

/**
 * @brief Deliver a command to the current initialized browser.
 * @param command Native action requested by the application.
 * @return True when the attached browser accepted the action.
 */
bool WebView::Perform(Detail::NativeWebView::Command command) {
    const auto browser = native_;
    return browser && status_ == Status::READY && browser->Perform(command);
}

/**
 * @brief Discard the browser and delay loading until this element is attached again.
 * @param host Host retiring the registration.
 */
void WebView::Detach(ElementHost& host) noexcept {
    if (registered_host_ == &host) {
        registered_host_ = nullptr;
        ++generation_;
        native_.reset();
        scene_image_.reset();
        status_             = Status::DETACHED;
        document_pending_   = true;
        foreground_pending_ = static_cast<bool>(foreground_);
    }
}

/**
 * @brief Verify that the native browser can accept focus.
 * @return True when native browser initialization succeeded.
 */
bool WebView::AcceptsFocus() const noexcept {
    return status_ == Status::READY;
}

/**
 * @brief Move focus into the browser on entry from the scene.
 * @param focused True on focus entry.
 */
void WebView::OnFocusChanged(bool focused) {
    if (const auto browser = native_) {
        if (focused) {
            browser->Focus();
        } else {
            browser->Blur();
        }
    }
}

/**
 * @brief Deliver an event while retaining the browser through native dispatch.
 * @param event View-local pointer input.
 * @return True when delivered to the browser.
 */
bool WebView::OnPointer(const PointerEvent& event) {
    const auto browser = native_;
    return browser &&
           browser->HandlePointer(event, SkSize::Make(bounds_.width(), bounds_.height()));
}

/**
 * @brief Send the default context-menu action through the same coordinates as pointer input.
 * @param point View-local logical position.
 * @return True when a scene or composition browser handled it.
 */
bool WebView::OnContextMenu(SkPoint point) {
    return OnPointer({PointerEvent::Type::CONTEXT_MENU, point.x(), point.y()});
}

/**
 * @brief Forward a logical pointer exit to the native browser.
 */
void WebView::OnPointerLeave() noexcept {
    if (const auto browser = native_) {
        browser->LeavePointer();
    }
}

/**
 * @brief Offer raw input to the page while retaining its adapter during callback dispatch.
 * @param event Native key event.
 * @return True if the browser consumed it.
 */
bool WebView::OnKeyInput(const KeyEvent& event) {
    const auto browser = native_;
    if (!browser || !registered_host_ || !browser->ComposesInScene()) {
        return false;
    }

    /*
     * Focus and the first key can arrive in one native event batch before the next scene paint.
     */
    browser->SetWindowKeyboardFocused(registered_host_->window_->HasNativeKeyboardFocus());
    return browser->HandleKey(event);
}

/**
 * @brief Apply a native input-method event to the page's current editing target.
 * @param event Platform text input.
 * @return True when accepted by the browser.
 */
bool WebView::OnTextInput(const TextInputEvent& event) {
    const auto browser = native_;
    return browser && browser->HandleTextInput(event);
}

/**
 * @brief Retire composition when the platform ends the native input session.
 */
void WebView::CancelTextComposition() noexcept {
    if (const auto browser = native_) {
        browser->CancelTextComposition();
    }
}

/**
 * @brief Read a full page editor snapshot for input-method adapters.
 * @return Editor state or a disabled context.
 */
TextInputState WebView::GetTextInputState() const {
    return QueryTextInputState(TextInputQuery::FULL);
}

/**
 * @brief Obtain just the context needed by a native adapter.
 * @param query Requested text or geometry.
 * @return Current browser editor state.
 */
TextInputState WebView::QueryTextInputState(TextInputQuery query) const {
    const auto browser = native_;
    if (!browser || !registered_host_ || !registered_host_->window_->HasNativeKeyboardFocus()) {
        return {};
    }
    return browser->QueryTextInputState(query);
}

}
