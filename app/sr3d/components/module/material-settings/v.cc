/**
 * @file v.cc
 * @brief Present one stable list of PBR controls for every preset.
 */
#include "v.h"
#include "../toggle-cell/v.h"
#include "../layout/v.h"
#include "../section/v.h"
#include "../material-kind/v.h"
#include "../material-label/v.h"
#include "../material-value/v.h"
#include "../action-layer/v.h"
#include "../button/v.h"
#include "../icon/v.h"
#include "../label/v.h"

namespace XOS::Sr3d::Detail {
namespace {
using C = Channel;

/** @brief Preserve the association with a preset after local changes. */
Node Preset(const Finish& finish, const Dispatch& send) {
    const auto name     = PresetTitle(int(finish.kind_), finish.preset_);
    const bool modified = finish != Recipe(finish.kind_, finish.preset_);
    return Row(7).Height(31).Children(
        Label(FamilyName(finish.kind_), kBodySize, kMuted).Width("36%").Attr("text-overflow", "ellipsis"),
        Row(7)
            .Grow(1)
            .Attr("flex-basis", 0)
            .Height(28)
            .Id("finish-list")
            .Background(kField)
            .Radius(6)
            .PaddingHorizontal(8)
            .Children(
                FinishBall(finish, 19),
                Label(name).Attr("text-overflow", "ellipsis").Grow(1).Attr("flex-basis", 0),
                Build::If(modified, [] { return Icon("brush", 12); }),
                Icon("chevron-down", 13),
                ActionLayer(name, Bind(send, Command::FINISH_MENU))));
}

/**
 * @brief Separate related PBR values without adding a second card or a disclosure target.
 * @param title Localized channel group heading.
 * @param icon White SVG identifying the group.
 * @param fields Permanently visible channel rows.
 * @return An inline heading and its controls on the common material surface.
 */
Node ChannelGroup(Key title, Key icon, Node&& fields) {
    return Build::Column().Children(
        Row(7).Height(32).Children(
            Icon(icon, 14),
            Label(title, kBodySize, kText)
                .Attr("text-vertical-align", "ink-center")
                .Attr("flex-shrink", 1)
                .Attr("text-overflow", "ellipsis"),
            SectionRule().Grow(1)),
        std::move(fields));
}

}

/**
 * @brief Separate surface response, emission and transmission without changing shader bindings.
 * @param state Document with one editable surface in the material inspector.
 * @param send Window-local command sink.
 * @return A vertical sequence of settings in stable order for every material type.
 */
Node MaterialSettings(const State& state, const Dispatch& send) {
    const auto& finish   = state.Surface();
    const bool  ceramic  = finish.kind_ == FinishKind::CERAMIC;
    const bool  thin     = finish.Get(C::THIN);
    const auto  controls = [&](std::initializer_list<C> keys) {
        auto list = Build::Column().Gap(1);
        for (const auto key : keys) {
            list.Children(MaterialValue(finish, key, send));
        }
        return list;
    };
    auto actions = Row(2).Children(
        Glyph("copy", "@pbrCopy", Bind(send, Command::FINISH_COPY))
            .Width(25)
            .Height(26)
            .IconSize(14),
        Glyph("pbr-paste", "@pbrPaste", Bind(send, Command::FINISH_PASTE))
            .Width(25)
            .Height(26)
            .IconSize(14)
            .Enabled(bool(state.copied_finish_)),
        SectionRule(true),
        Glyph("rotate-ccw", "@pbrReset", Bind(send, Command::FINISH_RESET))
            .Enabled(finish != Recipe(finish.kind_, finish.preset_))
            .Width(25)
            .Height(26)
            .IconSize(14));
    auto base =
        Build::Column()
            .Id("finish-parameters")
            .Gap(4)
            .Children(
                Preset(finish, send),
                controls({C::COLOR, C::METAL, C::ROUGH, C::REFLECT, C::IOR, C::NORMAL, C::AO}));
    auto transmission = controls({C::TRANSMISSION, C::ABSORPTION, C::SCATTER, C::RADIUS});
    transmission.Children(ToggleCell(
        "@pbrThin", thin, Bind(send, Command::FINISH_VALUE, FinishEdit(C::THIN, !thin))));
    base.Children(
        ChannelGroup("@pbrEmission", "light-sun", controls({C::EMISSION, C::EMISSION_POWER})),
        ChannelGroup(
            "@coatGroup",
            "square-stack",
            controls(
                {C::ANISOTROPY,
                 C::DIRECTION,
                 ceramic ? C::GLAZE : C::COAT,
                 ceramic ? C::GLAZE_ROUGH : C::COAT_ROUGH})),
        ChannelGroup("@transmitGroup", "edit-xray", std::move(transmission)),
        ChannelGroup("@grainGroup", "surface-grain", controls({C::GRAIN, C::GRAIN_SIZE, C::POROSITY})));
    return Section("@pbr", "palette", std::move(base), std::move(actions)).Id("material-settings");
}

}
