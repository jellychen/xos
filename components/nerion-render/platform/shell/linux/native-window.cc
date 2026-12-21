/**
 * @file native-window.cc
 * @brief Bind the Linux window to an exclusive transparent presentation surface.
 */

#include "../native-window.h"

#include <stdexcept>

namespace XOS::Nerion::Detail {

/**
 * @brief Preserve the native drawable and output transparency contract.
 * @param native Descriptor borrowed from the window on the event thread.
 * @return An alpha-capable presentation target.
 * @throws std::runtime_error If the window is closed or uses an unexpected protocol.
 */
Surface PresentationSurface(const UI::NativeDrawable& native) {
    /*
     * Use only handles obtained from the backend that owns the event connection.
     */
    if (native.kind_ == UI::NativeDrawable::Kind::X11) {
        return Surface::BorrowX11(native.display_, native.xid_, native.visual_id_)
            .WithCompositorAlpha();
    }
    if (native.kind_ == UI::NativeDrawable::Kind::WAYLAND) {
        return Surface::BorrowWayland(native.display_, native.handle_).WithCompositorAlpha();
    }
    throw std::runtime_error("The desktop shell has no compatible native drawable");
}

}
