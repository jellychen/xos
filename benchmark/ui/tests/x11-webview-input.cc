// Shared X11 fixture lookup and WebView keyboard input for full and reduced builds.
#include "common/functional/scope-exit.h"

#include <X11/extensions/XTest.h>
#include <X11/keysym.h>
#include <memory>
#include <string_view>

namespace XOS::UI {

/**
 * @brief Find the test window under either the X11 root or a window-manager frame.
 * @param display Test connection to the native server.
 * @param window Subtree root.
 * @param title Unique window name assigned by the test.
 * @return The matching client XID, or None.
 */
static ::Window FindWindowInTree(Display* display, ::Window window, std::string_view title) {
    char* rawName = nullptr;
    if (XFetchName(display, window, &rawName) && rawName) {
        const std::unique_ptr<char, decltype(&XFree)> name(rawName, XFree);
        if (name.get() == title) {
            return window;
        }
    }
    ::Window     root     = None;
    ::Window     parent   = None;
    ::Window*    children = nullptr;
    unsigned int count    = 0;
    if (!XQueryTree(display, window, &root, &parent, &children, &count)) {
        return None;
    }
    const std::unique_ptr<::Window, decltype(&XFree)> owned(children, XFree);
    for (unsigned int index = 0; index < count; ++index) {
        if (const auto found = FindWindowInTree(display, children[index], title); found != None) {
            return found;
        }
    }
    return None;
}

/**
 * @brief Search a stable X11 tree while a window manager may reparent its client frames.
 * @param display Dedicated test connection.
 * @param root Root of the test display.
 * @param title Unique window name assigned by the fixture.
 * @return The matching client XID, or None.
 */
::Window FindWindow(Display* display, ::Window root, std::string_view title) {
    XGrabServer(display);
    const XOS::Common::ScopeExit ungrab([display]() noexcept {
        XUngrabServer(display);
        XFlush(display);
    });
    return FindWindowInTree(display, root, title);
}

/**
 * @brief Deliver a physical keystroke to an already mapped WebView release fixture.
 * @param title Unique title of the fixture's native window.
 * @return True when XTest submitted both sides of the keystroke.
 */
bool TypeX11WebViewKey(std::string_view title) {
    const std::unique_ptr<Display, decltype(&XCloseDisplay)> connection(
        XOpenDisplay(nullptr), XCloseDisplay);
    if (!connection) {
        return false;
    }
    auto*      display = connection.get();
    const auto window  = FindWindow(display, DefaultRootWindow(display), title);
    const auto key     = XKeysymToKeycode(display, XK_a);
    if (window == None || !key) {
        return false;
    }
    XSetInputFocus(display, window, RevertToParent, CurrentTime);
    const bool pressed  = XTestFakeKeyEvent(display, key, True, CurrentTime);
    const bool released = XTestFakeKeyEvent(display, key, False, CurrentTime);
    XSync(display, False);
    return pressed && released;
}

}
