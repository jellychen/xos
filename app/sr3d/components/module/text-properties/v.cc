/**
 * @file v.cc
 * @brief Preserve the native editor, IME and caret while the viewport receives new geometry.
 */
#include "v.h"
#include "../section/v.h"
#include "../layout/v.h"
#include "../../act/font/m.h"
#include "components/ui/intl/localization-manager.h"
#include "../label/v.h"
#include "../button/v.h"
#include "../icon/v.h"
#include "../action-layer/v.h"
#include "../form-field/v.h"
#include "common/format/format.h"
#include "components/ui/view/controller/basic/text-field.h"
#include <charconv>
#include <array>

namespace XOS::Sr3d::Detail {
namespace {
constexpr std::array kInputs{
    "type-content",
    "type-size",
    "type-error",
    "type-limit",
    "type-depth",
    "type-radius",
    "type-rounds"};

Node Field(int index, Key label, float value, Key suffix = "", bool locked = false) {
    auto input = FormField(kInputs[index], label, Common::Format("{}", value))
                     .Height(28)
                     .PaddingHorizontal(8)
                     .Radius(5)
                     .Grow(1)
                     .Attr("flex-basis", 0)
                     .Attr("accent-color", kBlue)
                     .Attr("max-length", 12)
                     .Enabled(!locked);
    return Build::Column()
        .Id(std::string(kInputs[index]) + "-slot")
        .Grow(1)
        .Attr("flex-basis", 0)
        .Gap(3)
        .Children(
            Row(2).Height(16).Children(
                Label(label, kCaptionSize, kMuted).Grow(1).Attr("text-overflow", "ellipsis"),
                Label(suffix, kCaptionSize, kMuted)),
            std::move(input));
}
}

Node TextPanel(const TextSpec& t, const Dispatch& send, bool locked) {
    auto          modes    = Row(2).Height(30).Radius(7).Padding(2).Background(kChrome);
    constexpr Key labels[] = {"@textFlat", "@extrude", "@bevel", "@textRound"};
    constexpr Key icons[]  = {"text-flat", "edit-extrude", "edit-bevel", "edit-round"};
    for (int i = 0; i < 4; ++i) {
        modes.Children(Button(labels[i], Bind(send, Command::TEXT_PROFILE, i), icons[i])
                           .IconSize(14)
                           .IconGap(4)
                           .Id("type-profile-" + std::to_string(i))
                           .Height(26)
                           .Grow(1)
                           .Attr("flex-basis", 0)
                           .Attr("min-width", 0)
                           .Attr("min-height", 0)
                           .Padding(0)
                           .Radius(5)
                           .FontSize(kBodySize)
                           .Color(kText)
                           .Attr("raised", false)
                           .Attr("button-color", "transparent")
                           .Attr("hover-background", Tone("#414247", "#c3c9d1"))
                           .Enabled(!locked));
    }
    return Section(
               "@textObject",
               "type",
               Build::Column().Gap(8).Children(
                   FormField(kInputs[0], "@textObject", t.content_)
                       .Height(36)
                       .FontSize(16)
                       .Attr("max-length", 128)
                       .Attr("accent-color", kBlue)
                       .Enabled(!locked),
                   Row(8).Height(31).Radius(6).PaddingHorizontal(9).Background(kField).Children(
                       Icon("type", 15),
                       Build::Text(t.face_)
                           .Id("type-face")
                           .FontSize(kBodySize)
                           .Color(kText)
                           .Grow(1)
                           .Attr("flex-basis", 0)
                           .Attr("wrap", false)
                           .Attr("text-overflow", "ellipsis"),
                       Icon("chevron-right", 12),
                       ActionLayer("@fontPicker", Bind(send, Command::TEXT_PICK))
                           .Id("type-pick")
                           .Enabled(!locked)),
                   Row(8).Children(
                       Field(1, "@textSize", t.size_, "mm", locked),
                       Field(2, "@textThreshold", t.tolerance_, "mm", locked),
                       Field(3, "@textLimit", t.segments_, "", locked)),
                   SectionRule(),
                   std::move(modes),
                   Row(8)
                       .Id("type-dimensions")
                       .Children(
                           Field(4, "@depth", t.depth_, "mm", locked),
                           Field(5, "@radius", t.radius_, "mm", locked),
                           Field(6, "@textRounds", t.rounds_, "", locked)),
                   Build::Text(Translate("@textInvalid"))
                       .FontSize(kCaptionSize)
                       .Color(Tone("#ffa892", "#aa321e"))
                       .Id("type-warning")
                       .Attr("wrap", true),
                   Button("@convertMesh", Bind(send, Command::CONVERT_MESH), "mesh", kField)
                       .Id("type-convert")
                       .Height(28)
                       .IconSize(14)
                       .Enabled(!locked)),
               Label("", kCaptionSize, kAccent).Id("type-status"))
        .Id("type-panel");
}

void ShowTextProfile(UI::ElementGroup& root, const TextSpec& t) {
    const int mode = t.extrude_ ? t.rim_ + 1 : 0;
    for (int i = 0; i < 4; ++i) {
        auto b = root.FindViewById("type-profile-" + std::to_string(i));
        b->SetAttribute("button-color", i == mode ? kBlue : "transparent");
        b->SetAttribute("hover-background", i == mode ? kBlueHover : Tone("#414247", "#c3c9d1"));
    }
    root.FindViewById("type-dimensions")->SetVisible(t.extrude_);
    root.FindViewById("type-radius-slot")->SetVisible(mode >= 2);
    root.FindViewById("type-rounds-slot")->SetVisible(mode == 3);
    const auto face = SystemFonts::Find(t.face_);
    root.FindViewById("type-face")
        ->SetTextContent(
            face ? FontModel::Caption(*face, UI::LocalizationManager::GetInstance().GetLocale())
                 : t.face_);
}

void BindTextPanel(UI::ElementGroup& root, const Dispatch& send) {
    for (auto id : kInputs) {
        auto field = std::dynamic_pointer_cast<UI::TextField>(root.FindViewById(id));
        field->SetOnTextChanged([send](UI::TextField& field) {
            if (!field.HasMarkedText()) {
                send(Command::TEXT_EDIT, 0);
            }
        });
    }
    root.FindViewById("type-warning")->SetVisible(false);
}

bool ReadTextPanel(UI::ElementGroup& root, TextSpec& t) {
    const auto read = [&](int i) {
        return std::static_pointer_cast<UI::TextField>(root.FindViewById(kInputs[i]))->GetText();
    };
    const auto number = [&](int i, auto& value) {
        auto s = read(i);
        std::replace(s.begin(), s.end(), ',', '.');
        const auto end    = s.data() + s.size();
        auto       result = std::from_chars(s.data(), end, value);
        return result.ec == std::errc{} && result.ptr == end;
    };
    t.content_ = read(0);
    return number(1, t.size_) && number(2, t.tolerance_) && number(3, t.segments_) &&
           (!t.extrude_ || (number(4, t.depth_) && (!t.rim_ || number(5, t.radius_)) &&
                            (t.rim_ != 2 || number(6, t.rounds_)))) &&
           t.Valid();
}
}
