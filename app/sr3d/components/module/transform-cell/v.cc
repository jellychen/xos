/**
 * @file v.cc
 * @brief Compose an axis-aligned property row from three related values.
 */

#include "v.h"
#include "../layout/v.h"
#include "../transform-field/v.h"
#include "../label/v.h"
#include "../icon/v.h"
#include <array>

namespace XOS::Sr3d::Detail {

/**
 * @brief Compose an axis-aligned property row from three related values.
 * @param key Catalog key or literal text.
 * @param icon Monochrome property symbol.
 * @param id Stable prefix for the three live value slots.
 * @param reset Trailing reset control or the proportional size toggle.
 * @return A detached declaration owned by the caller.
 */
Node TransformCell(Key key, Key icon, Key id, Node reset) {
    return Row(kTransformGap)
        .Height(32)
        .Children(
            Row(4)
                .Width(kTransformCaption)
                .Children(
                    Icon(icon, 13).Opacity(.76f),
                    Label(key, kBodySize, Tone("#cacbd0", "#3e4754"))
                        .Grow(1)
                        .Attr("flex-basis", 0)
                        .Attr("text-overflow", "ellipsis")),
            Build::ForEach(
                std::array{"x", "y", "z"},
                [id, key](Key axis) {
                    const auto name =
                        Translate(key) + " " + static_cast<char>(axis.front() - 'a' + 'A');
                    const auto slot = std::string(id) + "-" + std::string(axis);
                    return Build::Column()
                        .Attr("flex-basis", 0)
                        .Grow(1)
                        .Height(26)
                        .OnCreate<UI::ElementGroup>([slot, name](UI::ElementGroup& host) {
                            host.AddChild(std::make_shared<TransformField>(slot, name));
                        });
                }),
            std::move(reset));
}
}
