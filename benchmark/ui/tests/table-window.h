#pragma once

#include "ui/backend/window.h"

namespace XOS::UI::Tests {
class TableWindow final : public Window {
public:

    TableWindow() : Window({.render_mode_ = RenderMode::CPU}) {
        SetNativeAppearance({.reduced_motion_ = true});
        SetNativeKeyboardFocus(true);
    }

    void SendKeyboardFocus(bool active) {
        SetNativeKeyboardFocus(active);
    }

    void SetNativeTitle(std::string_view) override {
    }

    WindowMetrics GetNativeMetrics() const noexcept override {
        return {320, 240, 1, 0};
    }

    bool Present(const SkPixmap&) override {
        return true;
    }

    void DestroyNative() noexcept override {
    }

    std::u16string        copied;
    ClipboardTextCallback pending;

    bool SetNativeClipboardText(std::u16string_view text) override {
        copied = text;
        return true;
    }

    bool RequestNativeClipboardText(ClipboardTextCallback callback) override {
        pending = std::move(callback);
        return true;
    }
};

}
