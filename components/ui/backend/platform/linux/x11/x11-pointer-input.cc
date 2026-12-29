/**
 * @file x11-pointer-input.cc
 * @brief Translates XInput2 pointer events and deduplicates emulated scroll packets.
 */

#include "x11-pointer-input.h"

#include "x11-connection.h"
#include "x11-window.h"
#include "common/functional/scope-exit.h"

#include <X11/extensions/XInput.h>

#include <algorithm>
#include <bit>
#include <cmath>
#include <limits>
#include <memory>
#include <utility>

namespace XOS::UI::Detail {

/**
 * @brief Negotiate XI 2.1 before subscribing to device metadata updates.
 * @param display Existing Xlib connection.
 * @param root Screen root used for device change notifications.
 */
X11PointerInput::X11PointerInput(Display* display, ::Window root) : display_(display) {
    int opcode = 0;
    int event  = 0;
    int error  = 0;
    int major  = 2;
    int minor  = 1;
    if (!XQueryExtension(display, "XInputExtension", &opcode, &event, &error) ||
        XIQueryVersion(display, &major, &minor) != Success || major != 2 || minor < 1) {
        return;
    }
    unsigned char events[XIMaskLen(XI_HierarchyChanged)]{};
    XISetMask(events, XI_DeviceChanged);
    XISetMask(events, XI_HierarchyChanged);
    XIEventMask mask{XIAllDevices, sizeof(events), events};
    if (XISelectEvents(display, root, &mask, 1) == Success) {
        opcode_ = opcode;
        QueryAxes(XIAllDevices);
    }
}

/**
 * @brief Select pointer events as a complete stream so compatibility buttons are distinguishable.
 * @param window Live application-owned XID.
 * @return True if native XI2 pointer events were selected.
 */
bool X11PointerInput::SelectWindow(::Window window) const {
    if (opcode_ < 0) {
        return false;
    }
    unsigned char events[XIMaskLen(XI_Leave)]{};
    XISetMask(events, XI_ButtonPress);
    XISetMask(events, XI_ButtonRelease);
    XISetMask(events, XI_Motion);
    XISetMask(events, XI_Enter);
    XISetMask(events, XI_Leave);
    XIEventMask mask{XIAllMasterDevices, sizeof(events), events};
    return XISelectEvents(display_, window, &mask, 1) == Success;
}

/**
 * @brief Load hardware scroll axes and their current positions without reusing stale IDs.
 * @param device Individual source or all extension devices.
 */
void X11PointerInput::QueryAxes(int device) {
    if (device == XIAllDevices) {
        RefreshScrollSources();
        axes_.clear();
    } else {
        axes_.erase(device);
    }
    const auto                                                       serial = NextRequest(display_);
    int                                                              count  = 0;
    const std::unique_ptr<XIDeviceInfo, decltype(&XIFreeDeviceInfo)> devices(
        XIQueryDevice(display_, device, &count), XIFreeDeviceInfo);
    for (int index = 0; devices && index < count; ++index) {
        const auto& info = devices.get()[index];
        if (info.enabled) {
            UpdateAxes(info.deviceid, info.classes, info.num_classes, serial);
        }
    }
}

/**
 * @brief Cache wheel and libinput finger sources once per device hierarchy change.
 */
void X11PointerInput::RefreshScrollSources() {
    using Source        = PointerEvent::ScrollSource;
    const auto mouse    = XInternAtom(display_, XI_MOUSE, False);
    const auto touchpad = XInternAtom(display_, XI_TOUCHPAD, True);
    const auto methods  = XInternAtom(display_, "libinput Scroll Methods Available", True);
    int        count    = 0;
    const std::unique_ptr<XDeviceInfo, decltype(&XFreeDeviceList)> devices(
        XListInputDevices(display_, &count), XFreeDeviceList);
    scroll_sources_.clear();
    for (int index = 0; devices && index < count; ++index) {
        const auto& device = devices.get()[index];
        const auto  id     = static_cast<int>(device.id);
        if (device.type == mouse) {
            scroll_sources_.emplace(id, Source::WHEEL_FRACTION);
        } else if (touchpad != None && device.type == touchpad && methods != None) {
            /*
             * Only libinput touchpads use an unchanged scroll valuator to report the stop.
             */
            int                                           propertyCount = 0;
            const std::unique_ptr<Atom, decltype(&XFree)> properties(
                XIListProperties(display_, id, &propertyCount), XFree);
            if (properties) {
                const auto end = properties.get() + propertyCount;
                if (std::find(properties.get(), end, methods) != end) {
                    scroll_sources_.emplace(id, Source::FINGER);
                }
            }
        }
    }
}

/**
 * @brief Pair scroll metadata with the valuator storing the corresponding native position.
 * @param device ID associated with the supplied class list.
 * @param classes Borrowed unordered XI2 class list.
 * @param count Class list length.
 * @param serial Serial associated with the initial positions.
 */
void X11PointerInput::UpdateAxes(
    int                    device,
    XIAnyClassInfo* const* classes,
    int                    count,
    unsigned long          serial) {
    const auto known = axes_.find(device);
    if (known != axes_.end() && std::ranges::any_of(known->second, [serial](const Axis& axis) {
            return axis.serial_ > serial;
        })) {
        /*
         * The server answered a newer baseline query while this notification was queued.
         */
        return;
    }
    std::array<Axis, 2> axes{};
    for (int index = 0; index < count; ++index) {
        if (classes[index]->type != XIScrollClass) {
            continue;
        }
        const auto& scroll = *reinterpret_cast<const XIScrollClassInfo*>(classes[index]);
        if (!std::isfinite(scroll.increment) || scroll.increment == 0 || scroll.number < 0 ||
            (scroll.scroll_type != XIScrollTypeHorizontal &&
             scroll.scroll_type != XIScrollTypeVertical)) {
            continue;
        }
        auto&      axis      = axes[scroll.scroll_type == XIScrollTypeVertical];
        const bool preferred = (scroll.flags & XIScrollFlagPreferred) != 0;
        if (axis.number_ >= 0 && (axis.preferred_ || !preferred)) {
            continue;
        }
        for (int candidate = 0; candidate < count; ++candidate) {
            if (classes[candidate]->type == XIValuatorClass) {
                const auto& value =
                    *reinterpret_cast<const XIValuatorClassInfo*>(classes[candidate]);
                if (value.number == scroll.number && std::isfinite(value.value)) {
                    axis = {scroll.number, scroll.increment, value.value, serial, preferred};
                    break;
                }
            }
        }
    }
    if (axes[0].number_ >= 0 || axes[1].number_ >= 0) {
        axes_.insert_or_assign(device, axes);
    } else {
        axes_.erase(device);
    }
}

/**
 * @brief Convert packed valuator changes to logical motion while tracking compatibility samples.
 * @param event XI2 motion event, including its physical source and optional valuators.
 * @param serial Sequence of the event on the owning Display.
 * @param released Set when a vertical libinput axis reports the end of contact.
 * @return Translated scroll or a pointer move carrying the event's client coordinates.
 */
PointerEvent
X11PointerInput::ReadMotion(const XIDeviceEvent& event, unsigned long serial, bool& released) {
    using Source = PointerEvent::ScrollSource;
    PointerEvent result{
        PointerEvent::Type::MOVE,
        static_cast<float>(event.event_x),
        static_cast<float>(event.event_y)};
    const auto found = axes_.find(event.sourceid);
    if (found == axes_.end() || !event.valuators.values) {
        return result;
    }
    const auto  source   = scroll_sources_.find(event.sourceid);
    const auto  kind     = source != scroll_sources_.end() ? source->second : Source::PRECISE;
    auto&       axes     = found->second;
    const bool  emulated = (event.flags & XIPointerEmulated) != 0;
    const auto* sample   = event.valuators.values;
    for (int byte = 0; byte < event.valuators.mask_len; ++byte) {
        for (unsigned bits = event.valuators.mask[byte]; bits; bits &= bits - 1) {
            const auto index = byte * 8 + std::countr_zero(bits);
            const auto value = *sample++;
            for (std::size_t direction = 0; direction < axes.size(); ++direction) {
                auto& axis = axes[direction];
                if (axis.number_ != index || serial < axis.serial_ || !std::isfinite(value)) {
                    continue;
                }

                /*
                 * A native button may already have delivered this movement. Refresh its baseline.
                 */
                const auto previous = std::exchange(axis.value_, value);
                if (emulated) {
                    continue;
                }
                const bool verticalFinger = direction == 1 && kind == Source::FINGER;
                if (verticalFinger && value == previous) {
                    /*
                     * libinput sends a zero-relative delta. Xorg preserves the axis bit
                     * and sends its unchanged absolute position in the cooked XI_Motion.
                     */
                    released = std::exchange(axis.finger_active_, false);
                    continue;
                }
                const auto distance = (value - previous) / axis.increment_ * X11Window::wheel_step_;
                if (std::abs(distance) <= std::numeric_limits<float>::max()) {
                    const auto pixels = static_cast<float>(distance);
                    (direction == 0 ? result.scroll_x_ : result.scroll_y_) = pixels;
                    if (verticalFinger && pixels != 0) {
                        result.scroll_begin_ = !std::exchange(axis.finger_active_, true);
                    }
                }
            }
        }
    }
    if (result.scroll_x_ != 0 || result.scroll_y_ != 0) {
        result.type_ = PointerEvent::Type::SCROLL;
        result.scroll_source_ =
            kind == Source::FINGER && result.scroll_y_ == 0 ? Source::PRECISE : kind;
    }
    result.scroll_time_ms_ = static_cast<std::uint32_t>(event.time);
    return result;
}

/**
 * @brief Decode one XI2 cookie on the existing event stream and route by its actual target XID.
 * @param cookie Generic event header supplied by Xlib.
 * @param connection Owning window registry.
 */
void X11PointerInput::Dispatch(XGenericEventCookie& cookie, X11Connection& connection) {
    if (cookie.extension != opcode_ || !XGetEventData(display_, &cookie)) {
        return;
    }
    const XOS::Common::ScopeExit finish([&]() noexcept { XFreeEventData(display_, &cookie); });
    switch (cookie.evtype) {
    case XI_HierarchyChanged: QueryAxes(XIAllDevices); break;
    case XI_DeviceChanged:    {
        const auto& change = *static_cast<const XIDeviceChangedEvent*>(cookie.data);
        UpdateAxes(change.sourceid, change.classes, change.num_classes, cookie.serial);
        break;
    }
    case XI_Enter:
    case XI_Leave: {
        const auto& crossing = *static_cast<const XIEnterEvent*>(cookie.data);
        if (const auto window = connection.FindWindow(crossing.event)) {
            if (cookie.evtype == XI_Enter) {
                if (crossing.mode == XINotifyNormal && crossing.detail != XINotifyInferior &&
                    axes_.contains(crossing.sourceid)) {
                    QueryAxes(crossing.sourceid);
                }
                window->ForwardPointer(
                    {PointerEvent::Type::MOVE,
                     static_cast<float>(crossing.event_x),
                     static_cast<float>(crossing.event_y)});
            } else {
                window->ForwardPointerLeave();
            }
        }
        break;
    }
    case XI_Motion:
    case XI_ButtonPress:
    case XI_ButtonRelease: {
        const auto& input = *static_cast<const XIDeviceEvent*>(cookie.data);
        if (const auto window = connection.FindWindow(input.event)) {
            if (cookie.evtype == XI_Motion) {
                bool       released = false;
                const auto motion   = ReadMotion(input, cookie.serial, released);
                if (released) {
                    window->ForwardPointer(
                        {.type_           = PointerEvent::Type::SCROLL,
                         .x_              = motion.x_,
                         .y_              = motion.y_,
                         .scroll_source_  = PointerEvent::ScrollSource::FINGER_END,
                         .scroll_time_ms_ = motion.scroll_time_ms_});
                }
                if ((!released || motion.type_ == PointerEvent::Type::SCROLL) &&
                    !window->IsClosed()) {
                    window->ForwardPointer(motion);
                }
            } else {
                if ((input.flags & XIPointerEmulated) && input.detail >= 4 && input.detail <= 7) {
                    const auto device = axes_.find(input.sourceid);
                    if (device != axes_.end()) {
                        const auto& axis = device->second[input.detail <= 5];
                        if (axis.number_ >= 0 && cookie.serial >= axis.serial_) {
                            break;
                        }
                    }
                }
                window->ForwardButton(
                    {.type_             = cookie.evtype == XI_ButtonPress ? PointerEvent::Type::DOWN
                                                                          : PointerEvent::Type::UP,
                     .x_                = static_cast<float>(input.event_x),
                     .y_                = static_cast<float>(input.event_y),
                     .extend_selection_ = (input.mods.effective & ShiftMask) != 0,
                     .toggle_selection_ = (input.mods.effective & ControlMask) != 0},
                    input.detail,
                    static_cast<int>(std::lround(input.root_x)),
                    static_cast<int>(std::lround(input.root_y)),
                    static_cast<xcb_timestamp_t>(input.time),
                    input.deviceid);
            }
        }
        break;
    }
    }
}

}
