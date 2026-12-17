/**
 * @file wpe-frame-test.cc
 * @brief Verifies that an offline WPE page feeds independently retained Skia images.
 */

#include "ui/platform/backend/linux/event-poll.h"
#include "ui/platform/backend/linux/wpe-web-view.h"
#include "ui/platform/key-event.h"
#include "ui/platform/pointer-event.h"
#include "ui/platform/text-input-state.h"

#include "include/core/SkImage.h"
#include "include/core/SkPixmap.h"
#include "include/core/SkSurface.h"

#include <iostream>

#include <xkbcommon/xkbcommon-keysyms.h>

namespace {

using namespace std::chrono_literals;
using namespace XOS::UI;
using namespace XOS::UI::Detail;

/**
 * @brief Pump the production GLib wait until a page publishes a matching frame.
 * @param browser Scene-backed WPE instance.
 * @param canvas Skia destination used to prepare frames.
 * @param color Expected color at the center of the page.
 * @return First matching immutable browser frame, or empty on timeout.
 */
sk_sp<SkImage> WaitForColor(NativeWebView& browser, SkCanvas& canvas, SkColor color) {
    const auto deadline = std::chrono::steady_clock::now() + 15s;
    while (std::chrono::steady_clock::now() < deadline) {
        LinuxEventPoll poll({});
        poll.Wait(25ms);
        poll.Dispatch();
        auto     image = browser.PrepareScene(canvas);
        SkPixmap pixels;
        if (image && image->width() > 100 && image->height() > 50 && image->peekPixels(&pixels) &&
            pixels.getColor(100, 50) == color) {
            return image;
        }
    }
    return {};
}

/**
 * @brief Wait for a web-process editor notification without depending on network traffic.
 * @param ready Predicate for the observed state.
 * @return True when the editor reached the requested state.
 */
bool WaitUntil(auto ready) {
    const auto deadline = std::chrono::steady_clock::now() + 5s;
    do {
        if (ready()) {
            return true;
        }
        LinuxEventPoll poll({});
        poll.Wait(25ms);
        poll.Dispatch();
    } while (std::chrono::steady_clock::now() < deadline);
    return false;
}

/**
 * @brief Evaluate a local editor assertion inside WebKit.
 * @param browser Live browser.
 * @param script Expression returning a Boolean.
 * @return True when the web process evaluated the expression to true.
 */
bool CheckPage(NativeWebView& browser, std::string_view script) {
    auto outcome = std::make_shared<std::optional<bool>>();
    if (!browser.EvaluateJavaScript(
            script, [outcome](auto json, auto) { *outcome = json == "true"; })) {
        return false;
    }
    return WaitUntil([&] { return outcome->has_value(); }) && **outcome;
}

/**
 * @brief Verify keyboard delivery, confirmed composition, and retirement of private editor state.
 * @param browser Live browser displaying the local test page.
 * @return True when browser values and exported editor metadata match.
 */
bool TestEditing(NativeWebView& browser) {
    if (!CheckPage(
            browser,
            "regular.focus(); document.activeElement === regular && document.hasFocus()") ||
        !WaitUntil([&] { return browser.QueryTextInputState(TextInputQuery::SUMMARY).enabled_; })) {
        std::cerr << "Focused HTML input was not activated\n";
        return false;
    }

    KeyEvent key{.code_ = 38, .symbol_ = XKB_KEY_a, .pressed_ = true};
    if (!browser.HandleKey(key)) {
        return false;
    }
    key.pressed_ = false;
    if (!browser.HandleKey(key) || !WaitUntil([&] {
            return browser.GetNavigationState().title_ == "key released" &&
                   browser.QueryTextInputState(TextInputQuery::TEXT).text_ == u"a";
        }) ||
        !CheckPage(browser, "regular.value === 'a' && keys.join(',') === 'keydown:a,keyup:a'")) {
        std::cerr << "DOM keyboard events or surrounding text did not reach WebKit\n";
        return false;
    }

    TextInputEvent edit;
    edit.type_       = TextInputEvent::Type::MARK;
    edit.text_       = u"😎拼";
    edit.mark_start_ = edit.mark_end_ = edit.text_.size();
    if (!browser.HandleTextInput(edit) ||
        !CheckPage(
            browser, "regular.value === 'a😎拼' && composition.includes('compositionstart')")) {
        std::cerr << "Native preedit did not begin a DOM composition\n";
        return false;
    }
    edit.type_ = TextInputEvent::Type::COMMIT;
    edit.text_ = u"😎拼音";
    if (!browser.HandleTextInput(edit) ||
        !CheckPage(
            browser, "regular.value === 'a😎拼音' && composition.includes('compositionend')") ||
        !WaitUntil([&] {
            auto state = browser.QueryTextInputState(TextInputQuery::SURROUNDING);
            return state.surrounding_ && state.surrounding_->text_ == "a😎拼音" &&
                   state.surrounding_->cursor_ == state.surrounding_->text_.size();
        })) {
        std::cerr << "Confirmed text or UTF-8 caret mapping was incorrect\n";
        return false;
    }

    edit.type_ = TextInputEvent::Type::REPLACE;
    edit.text_.clear();
    edit.replacement_ = std::pair<std::size_t, std::size_t>(4, 5);
    if (!browser.HandleTextInput(edit) || !CheckPage(browser, "regular.value === 'a😎拼'")) {
        std::cerr << "WebKit did not apply a surrounding-text deletion\n";
        return false;
    }

    if (!CheckPage(
            browser,
            "passwordField.focus(); passwordField.setSelectionRange(6, 6); "
            "document.activeElement === passwordField") ||
        !WaitUntil([&] {
            const auto state = browser.QueryTextInputState(TextInputQuery::SURROUNDING);
            return state.enabled_ && state.password_ && !state.surrounding_ &&
                   state.GetTextLength() == 0;
        })) {
        std::cerr << "Private editor state was not withheld\n";
        return false;
    }

    // Private inputs can compose while the native query remains redacted.
    edit.type_ = TextInputEvent::Type::MARK;
    edit.replacement_.reset();
    edit.text_       = u"候";
    edit.mark_start_ = edit.mark_end_ = edit.text_.size();
    if (!browser.HandleTextInput(edit) ||
        !CheckPage(browser, "passwordField.value === 'secret候'")) {
        std::cerr << "Private input did not receive a preedit\n";
        return false;
    }

    browser.SetWindowKeyboardFocused(false);
    edit.type_ = TextInputEvent::Type::COMMIT;
    edit.text_ = u"late";
    if (browser.QueryTextInputState(TextInputQuery::SUMMARY).enabled_ ||
        browser.HandleTextInput(edit) ||
        !WaitUntil([&] { return browser.GetNavigationState().title_ == "browser blurred"; }) ||
        !CheckPage(browser, "passwordField.value === 'secret' && !document.hasFocus()")) {
        std::cerr << "Focus loss did not retire the pending composition\n";
        return false;
    }
    return true;
}

}

/**
 * @brief Load a page, inject pointer input and verify retained frame ownership.
 * @return Zero on success.
 */
int main() {
    bool ready   = false;
    auto browser = CreateWpeWebView([&](bool accepted) { ready = accepted; });
    if (!ready || !browser || !browser->ComposesInScene()) {
        std::cerr << "WPE did not create a scene-backed viewport\n";
        return 1;
    }
    const auto surface  = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(240, 120));
    const auto viewport = SkRect::MakeWH(240, 120);
    browser->Place(viewport, viewport, 1);
    browser->SetUserAgent("UI-WPE-Frame/1.0");
    browser->Navigate(
        R"(<title>WPE fixture</title><style>html{background:#e03020}input{width:88px}</style>
           <input id="regular" aria-label="Text"><input type="password" id="passwordField"
           aria-label="Password" value="secret">
           <script>
           const keys=[], composition=[];
           addEventListener('blur',()=>document.title='browser blurred');
           for(const type of ['keydown','keyup'])
             regular.addEventListener(type,e=>keys.push(e.type+':'+e.key));
           regular.addEventListener('keyup',()=>document.title='key released');
           for(const type of ['compositionstart','compositionupdate','compositionend'])
             regular.addEventListener(type,e=>composition.push(e.type));
           addEventListener('click',()=>{document.documentElement.style.background='#2040e0';
           document.title=navigator.userAgent+':'+innerWidth})</script>)",
        true);
    const auto red = WaitForColor(*browser, *surface->getCanvas(), SkColorSetRGB(224, 48, 32));
    if (!red) {
        std::cerr << "WPE did not publish the initial red page frame\n";
        return 1;
    }
    browser->Focus();
    if (!browser->HandlePointer({PointerEvent::Type::DOWN, 100, 50}, SkSize::Make(viewport.width(), viewport.height())) ||
        !browser->HandlePointer({PointerEvent::Type::UP, 100, 50}, SkSize::Make(viewport.width(), viewport.height()))) {
        std::cerr << "WPE did not receive the pointer event\n";
        return 1;
    }
    const auto blue = WaitForColor(*browser, *surface->getCanvas(), SkColorSetRGB(32, 64, 224));
    if (!blue || browser->GetNavigationState().title_ != "UI-WPE-Frame/1.0:240") {
        std::cerr << "Pointer input did not update the WPE page and title\n";
        return 1;
    }
    if (!TestEditing(*browser)) {
        return 1;
    }
    for (const auto width : {310, 168, 282, 192}) {
        const auto resized = SkRect::MakeWH(width, 128);
        browser->Place(resized, resized, 1);
    }
    if (!WaitUntil([&] {
            const auto frame = browser->PrepareScene(*surface->getCanvas());
            return frame && frame->width() == 192 && frame->height() == 128;
        }) || !CheckPage(*browser, "innerWidth === 192 && innerHeight === 128")) {
        std::cerr << "WPE did not publish the final viewport after a resize burst\n";
        return 1;
    }
    browser.reset();
    SkPixmap retained;
    if (!red->peekPixels(&retained) || retained.getColor(100, 50) != SkColorSetRGB(224, 48, 32)) {
        std::cerr << "First image changed when the browser reused its buffers\n";
        return 1;
    }
    std::cout
        << "WPE page frames, pointer input, viewport, retained image, keyboard and IME passed\n";
    return 0;
}
