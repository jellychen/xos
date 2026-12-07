/**
 * @file x11-key-names.c
 * @brief Requests physical key names using the generated XKB C bindings.
 */

#define _POSIX_C_SOURCE 200809L
#include "x11-key-names.h"

#include <xcb/xcbext.h>
#include <xcb/xkb.h>

#include <errno.h>
#include <poll.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

/**
 * @brief Read a monotonic time suitable for budgeting optional XKB requests.
 * @return Monotonic milliseconds, or -1 if the clock is unavailable.
 */
static int64_t GetMonotonicMilliseconds(void) {
    struct timespec now;
    if (clock_gettime(CLOCK_MONOTONIC, &now) != 0) {
        return -1;
    }
    return (int64_t)now.tv_sec * 1000 + now.tv_nsec / 1000000;
}

/**
 * @brief Wait for an optional XKB reply without indefinitely delaying capture startup.
 * @param connection X11 connection borrowing the display transport.
 * @param sequence Checked XCB request sequence.
 * @param deadline Absolute monotonic deadline, in milliseconds.
 * @return An allocated reply to free, or NULL if the optional request did not complete.
 */
static void*
WaitForOptionalReply(xcb_connection_t* connection, unsigned int sequence, int64_t deadline) {
    struct pollfd socket = {xcb_get_file_descriptor(connection), POLLIN, 0};
    if (xcb_flush(connection) > 0) {
        for (;;) {
            void*                reply = NULL;
            xcb_generic_error_t* error = NULL;
            if (xcb_poll_for_reply(connection, sequence, &reply, &error)) {
                free(error);
                return reply;
            }

            const int64_t now = GetMonotonicMilliseconds();
            if (now < 0 || now >= deadline || xcb_connection_has_error(connection)) {
                break;
            }
            if (poll(&socket, 1, (int)(deadline - now)) < 0 && errno != EINTR) {
                break;
            }
        }
    }

    // The RECORD request can proceed independently on this connection.
    xcb_discard_reply(connection, sequence);
    return NULL;
}

/**
 * @brief Resolve the extension as part of the caller's next X server synchronization.
 * @param connection Display connection used for optional key names.
 */
void NxrHookerPrefetchX11KeyNames(xcb_connection_t* connection) {
    xcb_prefetch_extension_data(connection, &xcb_xkb_id);
}

/**
 * @brief Copy the negotiated XKB key-name range after checking the reply length.
 * @param connection Borrowed display connection that has not started RECORD capture.
 * @param names Four-byte name slots indexed by X11 keycode, with 256 entries.
 */
void NxrHookerReadX11KeyNames(xcb_connection_t* connection, char names[256][4]) {
    const xcb_query_extension_reply_t* extension = xcb_get_extension_data(connection, &xcb_xkb_id);
    if (!extension || !extension->present) {
        return;
    }

    // Both optional round trips share one budget.
    const int64_t start = GetMonotonicMilliseconds();
    if (start < 0) {
        return;
    }
    const int64_t                        deadline = start + 1000;
    const xcb_xkb_use_extension_cookie_t enable =
        xcb_xkb_use_extension(connection, XCB_XKB_MAJOR_VERSION, XCB_XKB_MINOR_VERSION);
    xcb_xkb_use_extension_reply_t* enabled =
        WaitForOptionalReply(connection, enable.sequence, deadline);
    const int supported = enabled && enabled->supported;
    free(enabled);
    if (!supported) {
        return;
    }

    const xcb_xkb_get_names_cookie_t query =
        xcb_xkb_get_names(connection, XCB_XKB_ID_USE_CORE_KBD, XCB_XKB_NAME_DETAIL_KEY_NAMES);
    xcb_xkb_get_names_reply_t* reply = WaitForOptionalReply(connection, query.sequence, deadline);

    // With only KeyNames requested, the variable payload is four bytes per key with no prefix.
    if (reply && reply->which == XCB_XKB_NAME_DETAIL_KEY_NAMES && reply->length == reply->nKeys &&
        (unsigned int)reply->firstKey + reply->nKeys <= 256U) {
        memcpy(
            names[reply->firstKey],
            xcb_xkb_get_names_value_list(reply),
            (size_t)reply->nKeys * sizeof(names[0]));
    }
    free(reply);
}
