/**
 * @file win32-input.cc
 * @brief Verifies Win32 character input across logical and native focus changes.
 */

#include "ui/platform/application.h"
#include "ui/platform/window-options.h"
#include "ui/view/base/element-group.h"
#include "ui/view/base/element-host.h"
#include "ui/view/controller/text-field.h"

#include "../../../common/functional/scope-exit.h"

#include <windows.h>
#include <imm.h>

#include <array>

namespace XOS::UI {

/**
 * @brief Check that native composition streams cannot survive an editor change.
 * @return True when retirement waits for a new start or IME key.
 */
bool CheckWin32ImeSession();

/**
 * @brief Send UTF-16 character messages through the production Win32 window procedure.
 * @param app Current Win32 test application.
 * @return True when partial characters stay within their original focus session.
 */
bool CheckWin32Input(Application& app) {
    using namespace std::chrono_literals;
    if (!CheckWin32ImeSession()) {
        return false;
    }
    auto window = app.OpenWindow({.title_ = "NXR native text focus check"});
    if (!window) {
        return false;
    }
    const XOS::Common::ScopeExit closeWindow([&]() noexcept { window->Close(); });
    const auto                   native = FindWindowW(nullptr, L"NXR native text focus check");
    if (!native) {
        return false;
    }
    auto root   = std::make_shared<ElementGroup>();
    auto first  = std::make_shared<TextField>();
    auto second = std::make_shared<TextField>();
    if (!root->AddChild(first) || !root->AddChild(second)) {
        return false;
    }
    auto host = ElementHost::Attach(window, root);
    window->SetVSyncEnabled(false);
    const auto deadline = Window::Clock::now() + 2s;
    while (first->GetBounds().isEmpty() && Window::Clock::now() < deadline && app.Pump(20ms)) {
    }
    SetFocus(native);
    if (GetFocus() != native || first->GetBounds().isEmpty() || !first->RequestFocus()) {
        return false;
    }

    // The two WM_CHAR messages that form U+1F600 must reach the same logical editor.
    constexpr WPARAM kHigh = 0xd83d;
    constexpr WPARAM kLow  = 0xde00;
    SendMessageW(native, WM_CHAR, kHigh, 0);
    if (!second->RequestFocus()) {
        return false;
    }
    SendMessageW(native, WM_CHAR, kLow, 0);
    if (!first->GetText().empty() || !second->GetText().empty()) {
        return false;
    }

    // Losing HWND focus must also discard a partial character in the retained editor.
    SendMessageW(native, WM_CHAR, kHigh, 0);
    SetFocus(nullptr);
    SetFocus(native);
    SendMessageW(native, WM_CHAR, kLow, 0);
    if (GetFocus() != native || !second->GetText().empty()) {
        return false;
    }

    SendMessageW(native, WM_CHAR, kHigh, 0);
    SendMessageW(native, WM_CHAR, kLow, 0);
    if (second->GetText() != "\xf0\x9f\x98\x80") {
        return false;
    }
    SendMessageW(native, WM_KEYDOWN, VK_BACK, 0);
    if (!second->GetText().empty() || !second->SetText("alpha beta")) {
        return false;
    }
    second->SetSelection(0, 0);
    {
        std::array<BYTE, 256> original{};
        if (!GetKeyboardState(original.data())) {
            return false;
        }
        const XOS::Common::ScopeExit restore([&]() noexcept { SetKeyboardState(original.data()); });
        auto                         modifiers = original;
        modifiers[VK_CONTROL]                  = 0x80;
        modifiers[VK_SHIFT]                    = 0;
        modifiers[VK_MENU]                     = 0;
        if (!SetKeyboardState(modifiers.data())) {
            return false;
        }
        SendMessageW(native, WM_KEYDOWN, VK_RIGHT, 0);
        if (host->GetTextInputState().caret_ != 6) {
            return false;
        }
        SendMessageW(native, WM_KEYDOWN, VK_BACK, 0);
        if (second->GetText() != "beta") {
            return false;
        }
        SendMessageW(native, WM_KEYDOWN, 'Z', 0);
        modifiers[VK_MENU] = 0x80;
        if (second->GetText() != "alpha beta" || !SetKeyboardState(modifiers.data())) {
            return false;
        }
        SendMessageW(native, WM_KEYDOWN, 'A', 0);
        const auto state = host->GetTextInputState();
        if (state.anchor_ != 6 || state.caret_ != 6) {
            return false;
        }
    }
    if (!second->SetText("keep")) {
        return false;
    }

    // An isolated IMM context has never received a result or cursor position from a keyboard.
    const auto context = ImmCreateContext();
    if (!context) {
        return false;
    }
    const auto                   previousContext = ImmAssociateContext(native, context);
    const XOS::Common::ScopeExit restoreContext([&]() noexcept {
        ImmAssociateContext(native, previousContext);
        ImmDestroyContext(context);
    });
    second->SetSelection(1, 3);
    SendMessageW(native, WM_IME_COMPOSITION, 0, GCS_RESULTSTR);
    auto state = host->QueryTextInputState(TextInputQuery::TEXT);
    if (state.text_ != u"keep" || state.anchor_ != 1 || state.caret_ != 3) {
        return false;
    }

    TextInputEvent composing;
    composing.type_     = TextInputEvent::Type::MARK;
    composing.text_     = u"候補";
    composing.mark_end_ = 1;
    if (!host->OnTextInput(composing)) {
        return false;
    }
    SendMessageW(native, WM_IME_COMPOSITION, 0, GCS_CURSORPOS);
    state = host->QueryTextInputState(TextInputQuery::TEXT);
    if (state.marked_ != composing.text_ || state.text_ != u"keep") {
        return false;
    }
    SetFocus(nullptr);
    SetFocus(native);
    state = host->QueryTextInputState(TextInputQuery::TEXT);
    if (GetFocus() != native || !state.enabled_ || !state.marked_.empty() ||
        state.text_ != u"keep" || state.anchor_ != 1 || state.caret_ != 3) {
        return false;
    }

    // A logical switch on the same HWND must also retire IMM events posted after the old end.
    SendMessageW(native, WM_IME_STARTCOMPOSITION, 0, 0);
    SendMessageW(native, WM_IME_ENDCOMPOSITION, 0, 0);
    const auto blur       = second->AddEventListener("blur", EventPhase::TARGET, [&](ViewEvent&) {
        SendMessageW(native, WM_IME_CHAR, 0x65e7, 0);
    });
    const bool movedFocus = first->RequestFocus();
    second->RemoveEventListener(blur);
    if (!movedFocus || !first->GetText().empty() || !host->OnTextInput(composing)) {
        return false;
    }
    SendMessageW(native, WM_IME_COMPOSITION, 0, 0);
    SendMessageW(native, WM_IME_ENDCOMPOSITION, 0, 0);
    SendMessageW(native, WM_IME_CHAR, 0x65e7, 0);
    state = host->QueryTextInputState(TextInputQuery::TEXT);
    if (!state.text_.empty() || state.marked_ != composing.text_ || second->GetText() != "keep") {
        return false;
    }

    SendMessageW(native, WM_IME_STARTCOMPOSITION, 0, 0);
    SendMessageW(native, WM_IME_CHAR, 0x65b0, 0);
    SendMessageW(native, WM_IME_ENDCOMPOSITION, 0, 0);
    SendMessageW(native, WM_IME_CHAR, 0x6587, 0);
    if (host->QueryTextInputState(TextInputQuery::TEXT).text_ != u"新文") {
        return false;
    }

    // IMM may deliver an unbracketed result after a new process key. Ordinary WM_CHAR stays live.
    SetFocus(nullptr);
    SendMessageW(native, WM_IME_CHAR, 0x65e7, 0);
    SendMessageW(native, WM_KEYDOWN, VK_BACK, 0);
    SetFocus(native);
    SendMessageW(native, WM_IME_CHAR, 0x65e7, 0);
    SendMessageW(native, WM_CHAR, 'a', 0);
    SendMessageW(native, WM_KEYDOWN, VK_PROCESSKEY, 0);
    SendMessageW(native, WM_IME_CHAR, 0x4e2d, 0);
    return GetFocus() == native &&
           host->QueryTextInputState(TextInputQuery::TEXT).text_ == u"新文a中";
}

}
