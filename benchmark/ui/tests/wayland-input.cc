/**
 * @file wayland-input.cc
 * @brief Exercises native Wayland keyboard delivery and local XKB Compose.
 */

#include "ui/platform/application.h"
#include "ui/platform/window-options.h"
#include "ui/view/base/element-group.h"
#include "ui/view/base/element-host.h"
#include "ui/view/controller/text-field.h"

#include <iostream>
#include <string>

namespace XOS::UI {

/**
 * @brief Check native editing steps driven by the nested Weston keyboard runner.
 * @return True when typing, Tab, undo and Compose reach the intended editor.
 */
bool CheckWaylandInput() {
    using namespace std::chrono_literals;
    auto app = Application::Create(BackendKind::WAYLAND);
    if (!app) {
        return false;
    }
    auto window = app->OpenWindow({.title_ = "NXR Wayland input check", .vsync_ = false});
    if (!window) {
        return false;
    }
    auto root   = std::make_shared<ElementGroup>();
    auto first  = std::make_shared<TextField>();
    auto second = std::make_shared<TextField>();
    if (!root->AddChild(first) || !root->AddChild(second)) {
        return false;
    }
    const auto host = ElementHost::Attach(window, root);
    const auto waitUntil = [&](const auto& ready) {
        const auto deadline = Window::Clock::now() + 4s;
        while (!ready() && Window::Clock::now() < deadline && app->Pump(20ms)) {
        }
        return ready();
    };
    if (!host || !waitUntil([&] { return !second->GetBounds().isEmpty(); }) ||
        !first->RequestFocus()) {
        return false;
    }

    std::cout << "wayland-input: type" << std::endl;
    if (!waitUntil([&] { return first->GetText() == "a" && second->GetText() == "b"; })) {
        std::cerr << "Wayland typing or Tab navigation failed\n";
        return false;
    }
    // A real keyboard event supplies the serial for compositor-controlled activation.
    if (window->BringToTop() && !app->Pump(20ms)) {
        std::cerr << "Wayland activation interrupted the connection\n";
        return false;
    }
    std::cout << "wayland-input: undo" << std::endl;
    if (!waitUntil([&] { return first->GetText() == "a" && second->GetText().empty(); })) {
        std::cerr << "Wayland Ctrl+Z did not undo the focused editor\n";
        return false;
    }
    std::cout << "wayland-input: compose" << std::endl;
    if (!waitUntil([&] { return second->GetText() == "\xc3\xa9"; })) {
        std::cerr << "Wayland local Compose did not commit the complete sequence\n";
        return false;
    }

    std::string expected = "\xc3\xa9";
    for (int index = 0; index < 12; ++index) {
        expected += "0123456789";
    }
    expected += "abcde🙂终";
    std::cout << "wayland-input: compose-long" << std::endl;
    if (!waitUntil([&] { return second->GetText() == expected; })) {
        std::cerr << "Wayland local Compose truncated the long Unicode replacement\n";
        return false;
    }
    std::cout << "wayland-input: undo-compose" << std::endl;
    if (!waitUntil([&] { return second->GetText() == "\xc3\xa9"; })) {
        std::cerr << "Wayland Ctrl+Z did not undo the long Compose result as one edit\n";
        return false;
    }

    std::cout << "wayland-input: switch" << std::endl;
    if (!waitUntil([&] { return first->GetText().size() > 1; }) || first->GetText() != "ae" ||
        second->GetText() != "\xc3\xa9") {
        std::cerr << "Wayland Compose crossed an editor focus boundary\n";
        return false;
    }
    if (!first->SetText("alpha beta")) {
        return false;
    }
    first->SetSelection(0, 0);
    std::cout << "wayland-input: word" << std::endl;
    if (!waitUntil([&] { return first->GetText() == "beta"; })) {
        std::cerr << "Wayland word movement or deletion failed\n";
        return false;
    }
    return true;
}

}
