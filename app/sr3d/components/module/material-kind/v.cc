/**
 * @file v.cc
 * @brief Browse material families without committing changes to the selected object.
 */
#include "v.h"
#include "../action-layer/v.h"
#include "../button/v.h"
#include "../label/v.h"
#include "../layout/v.h"

namespace XOS::Sr3d::Detail {
Key FamilyName(FinishKind kind) {
    static constexpr std::array names{
        "@pbrStandard", "@pbrMetal", "@pbrGlass", "@pbrCeramic", "@pbrResin", "@pbrClay"};
    return names.at(int(kind));
}

Node FinishBall(const Finish& finish, float size) {
    return Build::View("SvgView")
        .Attr(
            "svg",
            LoadIconSource(
                "pbr-kind-" + std::to_string(int(finish.kind_)),
                0xff000000u | finish.Get(Channel::COLOR)))
        .Width(size)
        .Height(size);
}

Node MaterialKinds(FinishKind family, const Dispatch& send) {
    auto row = Row(4).Height(62).Id("material-types");
    for (int i = 0; i < int(FinishKind::COUNT); ++i) {
        auto       kind   = static_cast<FinishKind>(i);
        const bool active = kind == family;
        const auto key    = FamilyName(kind);
        row.Children(Build::Column()
                         .Grow(1)
                         .Attr("flex-basis", 0)
                         .Height(60)
                         .Radius(7)
                         .Background(active ? Tone("#1e3a5b", "#dee9f9") : Tone("#1b1b1d", "#ecf0f6"))
                         .Attr("border-width", 1.25f)
                         .Attr("border-color", active ? "#579df7" : "transparent")
                         .Attr("align-items", "center")
                         .Attr("justify-content", "center")
                         .Gap(4)
                         .Transition()
                         .Children(
                             FinishBall(Recipe(kind), 30),
                             Label(key, kCaptionSize, active ? kText : kMuted, "center")
                                 .Width("100%")
                                 .Height(15),
                             ActionLayer(key, Bind(send, Command::FINISH_BROWSE, i))
                                 .Id("tip-pbr-kind-" + std::to_string(i))));
    }
    return row;
}
}
