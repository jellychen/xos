/**
 * @file v.cc
 * @brief Expose native window frame actions.
 */

#include "v.h"
#include "../button/v.h"
#include "../layout/v.h"
#include "components/ui/view/x/window-controls.h"

namespace XOS::Sr3d::Detail {

namespace {
constexpr UI::CaptionButtonLayout kCaption{
    .width_ = kTabActionPitch, .height_ = kTabHeight,
    .icon_offset_y_ = kTabActionTop + (kTabActionSize - kTabHeight) * .5f};
}

float TabActionRight(bool client, int following) noexcept {
    const float inset = client ? kCaption.StripWidth() + kTabActionGap * .5f : 12.f;
    return inset + kTabActionPitch * following;
}

Node WindowButtonSlot(float width) {
    return At(width - kCaption.StripWidth(), 0, kCaption.StripWidth(), kCaption.height_)
        .Id("frame-controls");
}

void AttachWindowButtons(UI::ElementGroup& root, const UI::Window& window, const Dispatch& send) {
    using Glyph = UI::CaptionButton::Glyph;
    auto slot = std::dynamic_pointer_cast<UI::ElementGroup>(root.FindViewById("frame-controls"));
    if (!slot) return;
    UI::WindowControls controls;
    controls.SetLayout(kCaption);
    controls.AttachTo(slot);
    controls.Sync(window, !CurrentPalette().light_, true);
    const auto bind = [&](Glyph glyph, Key label, Command command) {
        auto button = controls.GetButton(glyph);
        button->SetAttribute("window-action", "none");
        button->SetAttribute("accessibility-label", Translate(label));
        button->SetOnClick(Bind(send, command));
    };
    bind(Glyph::Minimize, "@minimize", Command::MINIMIZE);
    bind(Glyph::Zoom, "@maximize", Command::ZOOM);
    bind(Glyph::Close, "@close", Command::CLOSE);
}

}
