/**
 * @file native-web-view.cc
 * @brief Supplies shared defaults for independently composited browsers.
 */

#include "native-web-view.h"

#include "text-input-state.h"

#include "include/core/SkImage.h"

namespace XOS::UI::Detail {

/**
 * @brief Leave drawing to the system when the browser owns a native child.
 * @param canvas Unused destination for independently composed browsers.
 * @return Empty image.
 */
sk_sp<SkImage> NativeWebView::PrepareScene(SkCanvas& canvas) {
    static_cast<void>(canvas);
    return {};
}

/**
 * @brief Leave native input-method ownership with independently hosted browser children.
 * @param query Unused input-context request.
 * @return Disabled scene editor context.
 */
TextInputState NativeWebView::QueryTextInputState(TextInputQuery query) const {
    static_cast<void>(query);
    return {};
}

}
