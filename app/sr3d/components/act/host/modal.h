/**
 * @file modal.h
 * @brief Derive fixed-size dialog chrome from the owner and active desktop backend.
 */
#ifndef APP_SR3D_COMPONENTS_ACT_HOST_MODAL_H
#define APP_SR3D_COMPONENTS_ACT_HOST_MODAL_H

#include "components/ui/backend/window-options.h"

namespace XOS::Sr3d::Detail {

/** @brief Preserve AppKit's frame with hidden traffic lights and use client chrome elsewhere. */
inline UI::WindowOptions ModalOptions(const UI::WindowOptions& options, UI::BackendKind backend) {
    auto modal                          = options;
    modal.min_width_                    = 0;
    modal.min_height_                   = 0;
    modal.resizable_                    = false;
    modal.modal_                        = true;
    modal.extend_content_into_titlebar_ = true;
    modal.custom_title_bar_             = backend != UI::BackendKind::APPKIT;
    modal.hide_titlebar_buttons_        = !modal.custom_title_bar_;
    modal.titlebar_button_center_       = 0;
    modal.minimizable_                  = false;
    modal.maximizable_                  = false;
    return modal;
}

/** @brief Match the workspace title strip. AppKit retains its real caption buttons. */
inline void UseWorkspaceFrame(UI::WindowOptions& modal, float center) {
    modal.custom_title_bar_         = true;
    modal.hide_titlebar_buttons_    = false;
    modal.client_drag_regions_only_ = true;
    modal.titlebar_button_center_   = center;
    modal.closable_                 = true;
}

}

#endif
