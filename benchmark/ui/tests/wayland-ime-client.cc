/**
 * @file wayland-ime-client.cc
 * @brief Exercises a hosted editor using text-input-v3 events from a private compositor.
 */

#include "wayland-ime-scenario.h"

#include "ui/platform/application.h"
#include "ui/platform/window-options.h"
#include "ui/view/base/element-group.h"
#include "ui/view/base/element-host.h"
#include "ui/view/controller/basic/text-field.h"

#include <iostream>

namespace XOS::UI {

/**
 * @brief Verify native IME transactions, editing history and focus-scoped context.
 * @return True when all compositor-driven changes reach the intended editor.
 */
bool CheckWaylandIme() {
    using namespace std::chrono_literals;
    using namespace Test;
    auto app = Application::Create(BackendKind::WAYLAND);
    if (!app) {
        return false;
    }
    auto window = app->OpenWindow(
        {.title_ = "NXR Wayland IME test", .vsync_ = false, .render_mode_ = RenderMode::CPU});
    auto root   = std::make_shared<ElementGroup>();
    auto editor = std::make_shared<TextField>();
    auto secret = std::make_shared<TextField>();
    if (!window || !editor->SetMultiline(true) || !editor->SetText(kImeOriginal) ||
        !secret->SetInputType(TextField::InputType::PASSWORD) || !secret->SetText(kImePassword) ||
        !root->AddChild(editor) || !root->AddChild(secret)) {
        return false;
    }
    auto host = ElementHost::Attach(window, root);
    if (!host) {
        return false;
    }
    std::size_t frames = 0;
    window->SetFrameSubmissionCallback([&](const FrameSubmission&) { ++frames; });
    const auto wait =
        [&](const char* stage, const auto& ready, std::chrono::milliseconds poll = 20ms) {
            const auto deadline = Window::Clock::now() + 2s;
            while (!ready() && Window::Clock::now() < deadline && app->Pump(poll)) {
            }
            if (ready()) {
                return true;
            }
            std::cerr << "Wayland IME client did not reach " << stage << '\n';
            return false;
        };
    // Window titles provide an in-band barrier after any editor context sent on the connection.
    if (!wait("native layout", [&] { return !secret->GetBounds().isEmpty(); })) {
        return false;
    }
    editor->SetSelection(5, 4);
    const auto unfocusedFrames = frames;
    if (!editor->RequestFocus() ||
        !wait("laid-out native caret", [&] { return frames > unfocusedFrames; })) {
        return false;
    }
    window->SetTitle("ime:start");
    if (!wait("marked UTF-8 selection", [&] {
            const auto state = host->GetTextInputState();
            return state.text_ == u"A你🙂选界Z" && state.marked_ == u"候🙂補" &&
                   state.marked_start_ == 1 && state.marked_end_ == 3;
        })) {
        return false;
    }
    window->SetTitle("ime:compose");
    if (!wait("delete, commit and new preedit in one done", [&] {
            const auto state = host->GetTextInputState();
            return editor->GetText() == kImeReplacement && state.marked_ == u"新" &&
                   state.marked_replacement_ == std::pair<std::size_t, std::size_t>{3, 3};
        })) {
        return false;
    }
    window->SetTitle("ime:finish");
    if (!wait("empty done clears preedit only", [&] {
            return host->GetTextInputState().marked_.empty() &&
                   editor->GetText() == kImeReplacement;
        })) {
        return false;
    }
    window->SetTitle("ime:undo");
    if (!wait("native Ctrl+Z restores the original reverse selection", [&] {
            const auto state = host->GetTextInputState();
            return editor->GetText() == kImeOriginal && state.anchor_ == 5 && state.caret_ == 4;
        })) {
        return false;
    }
    const auto beforeCaretMove = frames;
    editor->SetSelection(7, 7);
    window->UpdateTextInput();
    if (!wait("redrawn caret before the older done", [&] { return frames > beforeCaretMove; })) {
        return false;
    }
    window->SetTitle("ime:stale");
    const std::string acknowledged = std::string(kImeOriginal) + "!";
    if (!wait("older done still applies a same-editor commit", [&] {
            return editor->GetText() == acknowledged;
        })) {
        return false;
    }
    window->SetTitle("ime:sync");
    if (!wait("keyboard moves the caret during the acknowledgement wait", [&] {
            const auto state = host->GetTextInputState();
            return state.caret_ == 7 && state.anchor_ == 7;
        })) {
        return false;
    }
    window->SetTitle("ime:external");
    if (!wait("matching done releases the pending editor context", [&] {
            return host->GetTextInputState().marked_ == u"旧";
        })) {
        return false;
    }
    window->SetTitle("ime:leave");
    if (!wait("surface leave cancels preedit", [&] {
            return host->GetTextInputState().marked_.empty() && editor->GetText() == acknowledged;
        })) {
        return false;
    }
    window->SetTitle("ime:enter");
    if (!wait("surface re-entry starts a new IME session", [&] {
            return host->GetTextInputState().marked_ == u"旧";
        })) {
        return false;
    }
    window->SetTitle("ime:tab");
    if (!wait("native Tab and private-field commit", [&] {
            return secret->GetText() != kImePassword;
        })) {
        return false;
    }
    const auto privateState = host->GetTextInputState();
    if (!privateState.password_ || !privateState.text_.empty() ||
        secret->GetText() != std::string(kImePassword) + "终" ||
        editor->GetText() != acknowledged ||
        !editor->SetText(MakeImeDocument(kImeDocumentScalars))) {
        std::cerr << "Wayland IME focus isolation or password context failed\n";
        return false;
    }
    editor->SetSelection(kImeDocumentScalars, kImeDocumentScalars);
    const auto beforeFocusReturn = frames;
    if (!editor->RequestFocus() ||
        !wait("redrawn caret for the long document", [&] { return frames > beforeFocusReturn; })) {
        return false;
    }
    const auto context = host->QueryTextInputState(TextInputQuery::SURROUNDING);
    if (!context.text_.empty() || !context.surrounding_ ||
        context.surrounding_->text_.size() != Detail::kNativeSurroundingLimit ||
        context.surrounding_->first_ != kImeDocumentScalars) {
        std::cerr << "Wayland IME client did not retain bounded context at the document offset\n";
        return false;
    }
    window->SetTitle("ime:large");
    const auto half = MakeImeDocument(kImeDocumentScalars / 2 - 1);
    if (!wait("two-sided scalar deletion at the center of bounded context", [&] {
            return editor->GetText() == half + "尾" + half;
        })) {
        return false;
    }
    window->SetTitle("ime:done");
    const auto hasRepeats = [&] { return editor->GetText().find("xxx") != std::string::npos; };
    if (!wait("repeated keys from one physical press", hasRepeats, 300ms)) {
        return false;
    }
    window->SetTitle("ime:repeat-release");
    if (!wait("release followed by the IME acknowledgement", [&] {
            return editor->GetText().find('|') != std::string::npos;
        })) {
        return false;
    }
    const auto unchanged = [&](const char* stage) {
        const auto text     = editor->GetText();
        const auto password = secret->GetText();
        const auto deadline = Window::Clock::now() + 250ms;
        while (Window::Clock::now() < deadline) {
            if (!app->Pump(20ms)) {
                return false;
            }
            if (editor->GetText() != text || secret->GetText() != password) {
                std::cerr << "Wayland key repeated after " << stage << '\n';
                return false;
            }
        }
        return true;
    };
    if (!unchanged("key release")) {
        return false;
    }
    const auto previousSize = editor->GetText().size();
    window->SetTitle("ime:repeat-switch");
    if (!wait("repeated backspace", [&] { return editor->GetText().size() + 3 <= previousSize; }) ||
        !secret->RequestFocus() || !unchanged("editor focus change")) {
        return false;
    }
    const auto privateSize = secret->GetText().size();
    window->SetTitle("ime:repeat-window");
    if (!wait("a new held key in the focused password field", [&] {
            return host->GetAccessibleFocus() == secret &&
                   secret->GetText().size() >= privateSize + 3;
        })) {
        return false;
    }
    window->SetTitle("ime:repeat-leave");
    if (!wait("keyboard leaves the surface", [&] { return !host->GetAccessibleFocus(); }) ||
        !unchanged("native window focus loss")) {
        return false;
    }
    window->SetTitle("ime:repeat-done");
    app->Pump(20ms);
    return true;
}

}
