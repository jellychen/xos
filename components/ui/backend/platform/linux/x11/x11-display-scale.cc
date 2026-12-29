/**
 * @file x11-display-scale.cc
 * @brief Reads live X11 desktop scale through RESOURCE_MANAGER.
 */

#include "x11-display-scale.h"

#include <X11/Xresource.h>

#include <charconv>
#include <cstdint>
#include <cstdlib>
#include <memory>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>

namespace XOS::UI::Detail {

/**
 * @brief Observe live resource updates before querying the initial DPI.
 * @param connection Borrowed XCB connection dedicated to the desktop event loop.
 * @param root Screen zero root window holding RESOURCE_MANAGER.
 */
X11DisplayScale::X11DisplayScale(xcb_connection_t* connection, xcb_window_t root)
    : connection_(connection), root_(root) {
    constexpr std::uint32_t kEvents = XCB_EVENT_MASK_PROPERTY_CHANGE;
    xcb_change_window_attributes(connection_, root_, XCB_CW_EVENT_MASK, &kEvents);
    XrmInitialize();
    scale_ = Read();
}

/**
 * @brief Read the latest DPI after the desktop updates or removes its resource property.
 * @param window Window named in the native event.
 * @param atom Property named in the native event.
 * @return True when the effective scale changed.
 */
bool X11DisplayScale::Update(xcb_window_t window, xcb_atom_t atom) {
    if (window != root_ || atom != XCB_ATOM_RESOURCE_MANAGER) {
        return false;
    }
    const auto scale = Read();
    return std::exchange(scale_, scale) != scale;
}

/**
 * @brief Parse the Xft.dpi resource without using the application's number locale.
 * @return Positive desktop scale, defaulting to one.
 */
float X11DisplayScale::Read() const {
    const auto resource = xcb_get_property(
        connection_, false, root_, XCB_ATOM_RESOURCE_MANAGER, XCB_ATOM_STRING, 0, 32768);
    const std::unique_ptr<xcb_get_property_reply_t, decltype(&std::free)> reply(
        xcb_get_property_reply(connection_, resource, nullptr), std::free);
    if (!reply || reply->type != XCB_ATOM_STRING || reply->format != 8) {
        return 1;
    }
    const std::string values(
        static_cast<const char*>(xcb_get_property_value(reply.get())),
        xcb_get_property_value_length(reply.get()));
    const std::unique_ptr<std::remove_pointer_t<XrmDatabase>, decltype(&XrmDestroyDatabase)>
             database(XrmGetStringDatabase(values.c_str()), XrmDestroyDatabase);
    XrmValue value{};
    char*    type = nullptr;
    if (!database || !XrmGetResource(database.get(), "Xft.dpi", "Xft.Dpi", &type, &value) ||
        !value.addr) {
        return 1;
    }
    const std::string_view text(value.addr);
    const auto             begin = text.find_first_not_of(" \t\r\n");
    if (begin == std::string_view::npos) {
        return 1;
    }
    const auto end    = text.data() + text.find_last_not_of(" \t\r\n") + 1;
    float      dpi    = 0;
    const auto parsed = std::from_chars(text.data() + begin, end, dpi);
    return parsed.ec == std::errc{} && parsed.ptr == end && dpi >= 48 && dpi <= 768 ? dpi / 96.f
                                                                                    : 1.f;
}

}
