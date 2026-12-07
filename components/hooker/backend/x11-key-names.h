/**
 * @file x11-key-names.h
 * @brief Bridges the generated C XKB headers to the C++ X11 backend.
 */

#ifndef NXR_HOOKER_BACKEND_X11_KEY_NAMES_H
#define NXR_HOOKER_BACKEND_X11_KEY_NAMES_H

#include <xcb/xcb.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Ask XCB to resolve the XKB extension before synchronizing the RECORD context.
 * @param connection Borrowed X11 connection before enabling RECORD streaming.
 */
void NxrHookerPrefetchX11KeyNames(xcb_connection_t* connection);

/**
 * @brief Read the core keyboard's physical names into an indexed keycode table.
 * @param connection Borrowed X11 connection before enabling RECORD streaming.
 * @param names Buffer of 256 four-byte entries, initialized to zero by the caller.
 * @pre The server has processed the prefetch issued by NxrHookerPrefetchX11KeyNames().
 * @details Missing XKB support, timeouts, and failed requests leave the table unchanged.
 */
void NxrHookerReadX11KeyNames(xcb_connection_t* connection, char names[256][4]);

#ifdef __cplusplus
}
#endif

#endif /* NXR_HOOKER_BACKEND_X11_KEY_NAMES_H */
