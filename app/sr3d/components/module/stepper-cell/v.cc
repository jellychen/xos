/**
 * @file v.cc
 * @brief Adjust a bounded numeric property with two discrete commands.
 */

#include "v.h"
#include "../layout/v.h"
#include "../label/v.h"
#include "../property-cell/v.h"
#include "../button/v.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Adjust a bounded numeric property with two discrete commands.
 * @param key Catalog key or literal text.
 * @param value Current display value.
 * @param minus Decrement callback.
 * @param plus Increment callback.
 * @return A detached declaration owned by the caller.
 */
Node StepperCell(Key key, Key value, const Click& minus, const Click& plus) {
    return PropertyCell(
        key,
        Row(0)
            .Background(Tone("#303034", "#eef0f3"))
            .Height(27)
            .Width("58%")
            .Radius(5)
            .Attr("box-shadow", "inset 0 0 0 0.5px #15ffffff")
            .Children(
                Glyph("chevron-left", Translate(key) + " −", minus)
                    .IconSize(13)
                    .Width(27)
                    .Height(27),
                Label(value, kBodySize, kText, "center").Grow(1).Attr("flex-basis", 0),
                Glyph("chevron-right", Translate(key) + " +", plus)
                    .IconSize(13)
                    .Width(27)
                    .Height(27)));
}

}
