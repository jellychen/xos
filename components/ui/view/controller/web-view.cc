/**
 * @file web-view.cc
 * @brief Connects WebView documents and focus to the native window browser.
 */

#include "web-view.h"

#include "../base/element-host.h"

#include <algorithm>

namespace XOS::UI {

/**
 * @brief Apply a declarative source or an ordinary view property.
 * @param name Attribute name.
 * @param value UTF-8 attribute value.
 * @return True when the attribute was accepted.
 */
bool WebView::SetAttribute(std::string_view name, std::string_view value) {
    if (name == "user-agent") {
        return SetCustomUserAgent(value);
    }
    if (name == "html") {
        SetHtml(value);
        return true;
    }
    return name == "src" ? SetUrl(value) : Element::SetAttribute(name, value);
}

/**
 * @brief Assign an HTTP(S) address or the blank page.
 * @param url UTF-8 browser address.
 * @return True for a supported source URL.
 */
bool WebView::SetUrl(std::string_view url) {
    if (url.find('\0') != std::string_view::npos ||
        (url != "about:blank" && !url.starts_with("https://") && !url.starts_with("http://"))) {
        return false;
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
 * @brief Stop a load in the active platform browser.
 * @return True on native acceptance.
 */
bool WebView::StopLoading() {
    return Perform(Detail::NativeWebView::Command::STOP);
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
    foreground_         = std::move(image);
    foreground_bounds_  = bounds;
    foreground_pending_ = true;
    Invalidate();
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
 * @param bounds Entire browser viewport in logical pixels.
 * @param clip Visible portion in logical pixels.
 * @param scale Window pixel scale.
 */
void WebView::Synchronize(Window& window, const SkRect& bounds, const SkRect& clip, float scale) {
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
        }
    }
    if (status_ == Status::UNAVAILABLE) {
        native_.reset();
        return;
    }
    if (native_) {
        float opacity = 1;
        for (const Element* element = this; element; element = element->parent_) {
            opacity *= element->GetOpacity();
        }
        native_->SetOpacity(opacity);
        native_->SetInputEnabled(IsEnabled());
        if (foreground_pending_) {
            foreground_pending_ = false;
            native_->SetForeground(foreground_.get(), foreground_bounds_);
        }
        native_->Place(bounds, clip, scale);
        if (document_pending_) {
            document_pending_  = false;
            const auto browser = native_;
            browser->Navigate(content_, html_);
        }
    }
}

/**
 * @brief Forward native navigation callbacks to the current delegate only.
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
            const auto delegate = element->navigation_delegate_.lock();
            return !delegate || delegate->ShouldNavigate(*element, url);
        },
        [current](WebNavigationPhase phase, std::string_view url, std::string_view error) {
            if (const auto element = current()) {
                if (const auto delegate = element->navigation_delegate_.lock()) {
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
    if (focused && native_) {
        native_->Focus();
    }
}

}
