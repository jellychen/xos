/**
 * @file modal-shade.h
 * @brief Frost the inactive work area behind owner-modal windows.
 */

#ifndef APP_POCKET_FOLDER_INTERACTION_DIALOG_MODAL_SHADE_H
#define APP_POCKET_FOLDER_INTERACTION_DIALOG_MODAL_SHADE_H

#include <components/ui/view/base/element-group.h>

namespace XOS::PocketFolder {

/**
 * @brief Full-client overlay for CPU windows. No captured file content survives a paint.
 */
class ModalShade final : public UI::ElementGroup {
private:

    /**
     * @brief Blur an already rendered full frame and apply a translucent scrim.
     * @param canvas Current window canvas, borrowed only during painting.
     * @param bounds Overlay rectangle in logical points.
     */
    void OnDraw(SkCanvas& canvas, const SkRect& bounds) override;
};

}  // namespace XOS::PocketFolder

#endif  // APP_POCKET_FOLDER_INTERACTION_DIALOG_MODAL_SHADE_H
