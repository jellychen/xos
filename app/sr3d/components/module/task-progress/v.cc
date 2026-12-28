/**
 * @file v.cc
 * @brief Show motion while an asynchronous geometry task runs.
 */
#include "v.h"
#include "../layout/v.h"

#include <cmath>

namespace XOS::Sr3d::Detail {

/**
 * @brief Animate an indeterminate track without manufacturing a completion percentage.
 * @param animate Enable motion when the user permits animation.
 * @return A low-contrast progress rail with a window-local moving segment.
 */
Node TaskProgress(bool animate) {
    auto bar = Build::Column().Height(3).Width("35%").Radius(2).Background(kBlue);
    if (animate) {
        bar.OnCreate<UI::ElementGroup>([](UI::ElementGroup& item) {
            item.SetAnimationLoop([weak = item.weak_from_this()](double seconds) {
                const auto view = weak.lock();
                if (view && view->GetParent()) {
                    const float width = view->GetParent()->GetBounds().width();
                    const float offset = .325f * width * (1.f - float(std::cos(seconds * 4)));
                    view->SetTransform(SkMatrix::Translate(offset, 0));
                }
            });
        });
    }
    return Build::Column().Height(3).Radius(2).Background(Tone("#414145", "#d7dae0"))
        .Children(std::move(bar));
}

}
