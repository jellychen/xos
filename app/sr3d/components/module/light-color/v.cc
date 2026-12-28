/**
 * @file v.cc
 * @brief Open the native light picker from a color well and a hex readout.
 */
#include "v.h"
#include "../button/v.h"
#include "../action-layer/v.h"
#include "../icon/v.h"
#include "../label/v.h"
#include "../layout/v.h"
#include "common/format/format.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Open the native light picker from a color well and a hex readout.
 * @param color Current sRGB selection.
 * @param command Destination color command.
 * @param send Window event publisher.
 * @return Detached control declaration.
 */
Node LightColor(int color, Command command, const Dispatch& send) {
    const auto hex = Common::Format("#{:06X}", color);
    const auto id  = command == Command::LIGHT_COLOR ? "lamp-color" : "ambient-color";
    return Row(7).Height(31).Children(
        Label("@lightTint", kBodySize, Tone("#c9c9cf", "#3e4754")).Width("36%").Attr("text-overflow", "ellipsis"),
        Build::Column()
            .Grow(1)
            .Attr("flex-basis", 0)
            .Children(
                Row(8)
                    .Id(id)
                    .Height(27)
                    .Radius(5)
                    .PaddingHorizontal(7)
                    .Background(Tone("#333437", "#eef0f3"))
                    .Children(
                        Build::Column()
                            .Grow(1)
                            .Attr("flex-basis", 0)
                            .Height(15)
                            .Radius(3)
                            .Background(hex)
                            .Attr("border-width", .5f)
                            .Attr("border-color", Tone("#35ffffff", "#20243d5a")),
                        Label(hex, kBodySize),
                        Icon("chevron-down", 12),
                        ActionLayer("@lightTint", Bind(send, Command::COLOR_MENU, int(command))))));
}

}
