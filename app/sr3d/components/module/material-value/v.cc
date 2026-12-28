/**
 * @file v.cc
 * @brief Present physical units over the same editable slider as the sculpt radius.
 */
#include "v.h"
#include "../action-layer/v.h"
#include "../button/v.h"
#include "../label/v.h"
#include "../layout/v.h"
#include "../transform-field/v.h"
#include "common/format/format.h"

namespace XOS::Sr3d::Detail {
namespace {
using C = Channel;
constexpr std::array kLabels{
    "@pbrColor",    "@metal",         "@rough",         "@normal",          "@occlusion",
    "@pbrReflect",  "@pbrAnisotropy", "@pbrDirection",  "@pbrTransmission", "@pbrIor",
    "@pbrAbsorb",   "@pbrGlaze",      "@pbrGlazeRough", "@pbrScatter",      "@pbrRadius",
    "@pbrGrain",    "@pbrPores",      "@pbrGrainSize",  "@pbrCoat",         "@pbrCoatRough",
    "@pbrU",        "@pbrV",          "@rotate",        "@pbrThin",         "@pbrCoat",
    "@lightTint",   "@pbrGlowPower"};
static_assert(kLabels.size() == int(C::COUNT));

/** @brief Keep the unit suffix outside the text editor. */
Key Unit(C key) {
    switch (key) {
    case C::ABSORPTION:
    case C::RADIUS:     return " mm";
    case C::DIRECTION:
    case C::ROTATION:   return "°";
    case C::GRAIN_SIZE: return " ×";
    default:            return "";
    }
}

/** @brief Only enable dependencies that affect the selected shader. */
bool Available(const Finish& finish, C key) {
    switch (key) {
    case C::DIRECTION:   return finish.Get(C::ANISOTROPY) > 0;
    case C::ABSORPTION:  return !finish.Get(C::THIN) && finish.Get(C::TRANSMISSION) > 0;
    case C::COAT_ROUGH:  return finish.Get(C::COATED) && finish.Get(C::COAT) > 0;
    case C::RADIUS:      return !finish.Get(C::THIN) && finish.Get(C::SCATTER) > 0;
    case C::GLAZE_ROUGH: return finish.Get(C::GLAZE) > 0;
    case C::GRAIN_SIZE:  return finish.Get(C::GRAIN) > 0;
    default:             return true;
    }
}

/** @brief A drag emits only transient shader updates until pointer release. */
Node Slider(const Finish& finish, C key, const Dispatch& send) {
    const int  value   = key == C::COAT && !finish.Get(C::COATED) ? 0 : finish.Get(key);
    const bool enabled = Available(finish, key);
    return Build::Column()
        .Height(26)
        .Grow(1)
        .Attr("flex-basis", 0)
        .OnCreate<UI::ElementGroup>([send, key, enabled, value](UI::ElementGroup& host) {
            auto field = std::make_shared<TransformField>(
                "pbr-value-" + std::to_string(int(key)), Translate(kLabels[int(key)]));
            host.AddChild(field);
            const auto limits = Range(key);
            field->BindInteger(
                value,
                limits.low_,
                limits.high_,
                std::string(Unit(key)),
                [key, send](float next) {
                    send(Command::FINISH_VALUE, FinishEdit(key, int(next)));
                },
                limits.divisor_);
            field->SetScalarPreview([key, send](std::optional<int> next) {
                send(Command::FINISH_PREVIEW, next ? FinishEdit(key, *next) : -1);
            });
            if (!enabled) {
                field->Present(value, true, true);
            }
        });
}

/** @brief Render the same sRGB code that the shared picker edits. */
Node Well(const Finish& finish, C key, const Dispatch& send) {
    auto hex = Common::Format("#{:06X}", finish.Get(key));
    return Row(6)
        .Grow(1)
        .Attr("flex-basis", 0)
        .Height(26)
        .Id(key == C::EMISSION ? "finish-emission" : "finish-color")
        .Radius(5)
        .Background(kField)
        .PaddingHorizontal(5)
        .Children(
            Build::Column().Grow(1).Height(18).Radius(4).Background(hex),
            Label(hex, kCaptionSize, kText, "center").Width(58),
            ActionLayer(kLabels[int(key)], Bind(send, Command::FINISH_PICKER, int(key))));
}
}

Node MaterialValue(const Finish& finish, Channel key, const Dispatch& send) {
    const auto label     = kLabels[int(key)];
    const bool color     = key == C::COLOR || key == C::EMISSION;
    const bool supported = color || key == C::METAL || key == C::ROUGH || key == C::NORMAL ||
                           key == C::AO || key == C::GLAZE || key == C::GLAZE_ROUGH ||
                           key == C::TRANSMISSION || key == C::COAT || key == C::COAT_ROUGH ||
                           key == C::ANISOTROPY;
    const int map = finish.maps_[int(key)].kind_;
    return Row(7).Height(30).Children(
        Label(label, kBodySize, Available(finish, key) ? Tone("#c9c9cf", "#3e4754") : Tone("#97979e", "#6b737e"))
            .Width("36%")
            .Attr("text-overflow", "ellipsis"),
        color ? Well(finish, key, send) : Slider(finish, key, send),
        supported ? Glyph(
                        map ? "paint-check" : "pbr-image",
                        "@pbrMap",
                        Bind(send, Command::FINISH_MAP_MENU, int(key)),
                        map != 0)
                        .Id("finish-map-" + std::to_string(int(key)))
                        .IconSize(14)
                        .Height(24)
                        .Width(24)
                        .Enabled(Available(finish, key))
                  : Build::Column().Width(24));
}
}
