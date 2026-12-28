/**
 * @file v.h
 * @brief One localized tool hint per native window.
 */
#ifndef APP_SR3D_COMPONENTS_MODULE_TOOL_HINT_V_H
#define APP_SR3D_COMPONENTS_MODULE_TOOL_HINT_V_H

#include "../base/base.h"
#include <chrono>

namespace XOS::Sr3d::Detail {

/**
 * @brief Read the visible tool name from the current native accessibility tree.
 */
class ToolHint final {
public:

    /** @brief Observe this window without retaining the host or its controls. */
    explicit ToolHint(const std::shared_ptr<UI::ElementHost>& host) : host_(host) {
    }

    /** @brief Mount a single auto-sized label in the workspace. */
    [[nodiscard]] static Node BuildLabel(bool animate, bool right);

    /** @brief Observe pointer motion even when the tool itself is disabled. */
    void Pointer(UI::Window::PointerPhase phase, const UI::PointerEvent& event);

private:

    /** @brief Hide before a click, drag, scroll or window exit. */
    void Hide();

    std::chrono::steady_clock::time_point reveal_{};
    std::chrono::steady_clock::time_point warm_until_{};
    std::weak_ptr<UI::ElementHost>        host_;
    std::weak_ptr<UI::Element>            current_;
    std::weak_ptr<UI::Element>            label_;
    bool                                  pressed_ = false;
};
}
#endif
