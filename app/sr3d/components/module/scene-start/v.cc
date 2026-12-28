/**
 * @file v.cc
 * @brief Provide a direct path from an empty viewport to a selected object.
 */

#include "v.h"
#include "../button/v.h"
#include "../layout/v.h"
#include "../section/v.h"
#include <array>

namespace XOS::Sr3d::Detail {

Node SceneStart(const State& state, const Dispatch& send) {
    const bool ready = state.ObjectReady();
    return Section(
        "@firstModel",
        "box",
        Build::Column().Gap(6).Children(
            Primary(
                state.importing_ ? "@modelLoading" : "@loadMesh",
                "import-model",
                Bind(send, Command::IMPORT_MODEL))
                .Id("start-import")
                .Enabled(ready),
            Row(5).Children(Build::ForEach(std::array{0, 1, 2}, [&](int kind) {
                const auto suffix = std::to_string(kind);
                return Button(
                           "@shape" + suffix,
                           Bind(send, Command::ADD, kind),
                           "shape-" + suffix,
                           kField)
                    .Id("start-shape-" + suffix)
                    .Grow(1)
                    .Attr("flex-basis", 0)
                    .PaddingHorizontal(3)
                    .IconGap(4)
                    .IconSize(13)
                    .Enabled(ready);
            }))));
}

}
