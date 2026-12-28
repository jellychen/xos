/**
 * @file v.cc
 * @brief Composite a registered sample texture in a clipped viewport.
 */

#include "v.h"
#include "../layout/v.h"
#include "components/ui/view/controller/basic/image.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Composite a registered sample texture in a clipped viewport.
 * @param name Resource name.
 * @param x Left offset in points.
 * @param y Top offset in points.
 * @param width Available width in logical points.
 * @param height Available height in logical points.
 * @return A detached declaration owned by the caller.
 */
Node SceneLayer(Key name, float x, float y, float width, float height) {
    return At(x, y, width, height)
        .Children(Build::View("ImageView")
                      .Width("100%")
                      .Height("100%")
                      .OnCreate<UI::ImageView>([image = LoadLayer(name)](UI::ImageView& view) {
                          view.SetFit(UI::ImageView::Fit::FILL);
                          view.SetImage(image);
                      }));
}

}
