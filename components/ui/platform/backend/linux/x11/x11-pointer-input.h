/**
 * @file x11-pointer-input.h
 * @brief Tracks the native pointer stream and scroll valuators for an X11 connection.
 */

#ifndef NXR_UI_PLATFORM_BACKEND_LINUX_X11_POINTER_INPUT_H
#define NXR_UI_PLATFORM_BACKEND_LINUX_X11_POINTER_INPUT_H

#include "platform/pointer-event.h"

#include <X11/extensions/XInput2.h>

#include <array>
#include <map>

namespace XOS::UI::Detail {

class X11Connection;

/**
 * @brief Subscribes application windows to XInput 2.1 pointer input when available.
 */
class X11PointerInput final {
public:

    /**
     * @brief Negotiate smooth scrolling and listen for device changes on the root.
     * @param display Borrowed Xlib connection that owns the ordinary event queue.
     * @param root Native root used for device change notifications.
     */
    X11PointerInput(Display* display, ::Window root);

    /**
     * @brief Subscribe a newly created client window to XI2 pointer events.
     * @param window Live owned window, before it is mapped.
     * @return True when the window should use XI2 for its native pointer stream.
     */
    [[nodiscard]] bool SelectWindow(::Window window) const;

    /**
     * @brief Translate a generic XInput event and deliver it to its application window.
     * @param cookie Xlib event header, whose payload is acquired for this call.
     * @param connection Owning runtime with the native window registry.
     */
    void Dispatch(XGenericEventCookie& cookie, X11Connection& connection);

private:

    /**
     * @brief One preferred or sole native scroll axis with its latest absolute sample.
     */
    struct Axis {
        /**
         * @brief Valuator bit index, or minus one when the direction is unsupported.
         */
        int number_ = -1;

        /**
         * @brief Signed device units per wheel step, including the native scroll direction.
         */
        double increment_ = 0;

        /**
         * @brief Most recent absolute sample from a device reply or motion event.
         */
        double value_ = 0;

        /**
         * @brief Request or event serial at which the scroll baseline was set.
         */
        unsigned long serial_ = 0;

        /**
         * @brief True when the server selected this axis for legacy button emulation.
         */
        bool preferred_ = false;

        /**
         * @brief Whether libinput has delivered movement on this vertical finger axis.
         */
        bool finger_active_ = false;
    };

    /**
     * @brief Query current axis definitions and rebase deltas after focus or hardware changes.
     * @param device Source device ID or XIAllDevices.
     */
    void QueryAxes(int device);

    /**
     * @brief Cache device types on hierarchy changes because XI2 valuators carry no source type.
     */
    void RefreshScrollSources();

    /**
     * @brief Install horizontal and vertical scroll axes from one native class list.
     * @param device Source device whose valuators will be received.
     * @param classes Borrowed native device class list, in arbitrary order.
     * @param count Number of class pointers in the list.
     * @param serial Xlib sequence at which the baseline was captured.
     */
    void UpdateAxes(int device, XIAnyClassInfo* const* classes, int count, unsigned long serial);

    /**
     * @brief Decode the scroll axes carried in an XI_Motion packet.
     * @param event Native pointer motion with a packed valuator array.
     * @param serial Serial of the Xlib event.
     * @param released Set when a vertical finger scroll ended in this packet.
     * @return Pointer move or a smooth scroll in logical pixels, with native hit coordinates.
     */
    [[nodiscard]] PointerEvent
    ReadMotion(const XIDeviceEvent& event, unsigned long serial, bool& released);

    /**
     * @brief Xlib display borrowed from the runtime.
     */
    Display* display_;

    /**
     * @brief XInput extension opcode, or minus one when XI2 scrolling is unavailable.
     */
    int opcode_ = -1;

    /**
     * @brief Horizontal and vertical scroll baselines indexed by physical source device.
     */
    std::map<int, std::array<Axis, 2>> axes_;

    /**
     * @brief Physical mouse and libinput touchpad sources classified at enumeration time.
     */
    std::map<int, PointerEvent::ScrollSource> scroll_sources_;
};

}

#endif
