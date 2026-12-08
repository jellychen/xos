/**
 * @file display.h
 * @brief Native user-side graphics and input calls.
 */

#ifndef MINIOS_USER_DISPLAY_H
#define MINIOS_USER_DISPLAY_H

#include "abi/display.h"
#include "abi/input-event.h"

namespace XOS::MiniOS::User {

/**
 * @brief Acquires the graphical device until this process exits.
 * @param width Receives screen width in pixels.
 * @param height Receives screen height in pixels.
 * @return True when the device is available to the caller.
 */
[[nodiscard]] bool AcquireDisplay(int& width, int& height) noexcept;

/**
 * @brief Presents a packed buffer of 32-bit pixels to the given screen rectangle.
 * @param pixels Borrowed source of width times height pixels.
 * @param region Destination region in screen pixels.
 * @return True when the region was accepted.
 */
[[nodiscard]] bool PresentPixels(const uint32_t* pixels, const Abi::DisplayRegion& region) noexcept;

/**
 * @brief Waits for device events and returns them in a bounded batch.
 * @param events Writable event array.
 * @param capacity Maximum number of events to receive, at most 32.
 * @param wakeFd Optional PTY master or output pipe, or -1 for input only.
 * @return Event count, zero when output is ready, or -1 with errno set.
 */
[[nodiscard]] int
ReadDisplayInput(Detail::InputEvent* events, unsigned capacity, int wakeFd = -1) noexcept;

/**
 * @brief Waits for device input or any of the supplied output descriptors.
 * @param events Writable event array.
 * @param capacity Maximum number of events to receive, at most 32.
 * @param wakeFds Optional array of PTY masters or output pipes.
 * @param wakeCount Descriptor count, at most Abi::kDisplayWakeDescriptors.
 * @return Event count, zero when a descriptor is ready, or -1 with errno set.
 */
[[nodiscard]] int ReadDisplayInput(
    Detail::InputEvent* events,
    unsigned            capacity,
    const int*          wakeFds,
    unsigned            wakeCount) noexcept;

}  // namespace XOS::MiniOS::User

#endif
