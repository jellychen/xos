/**
 * @file ramfb.h
 * @brief QEMU ramfb framebuffer discovery through the Arm virt fw_cfg device.
 */

#ifndef MINIOS_DRIVERS_RAMFB_H
#define MINIOS_DRIVERS_RAMFB_H

#include <stdint.h>

namespace XOS::MiniOS::Detail {

/*
 * Fixed desktop mode in pixels.
 */
constexpr int kDisplayWidth  = 800;
constexpr int kDisplayHeight = 600;

/**
 * @brief Publishes a guest RAM framebuffer to the QEMU display.
 * @return Writable XRGB8888 pixels, or null when ramfb is absent or rejected.
 */
[[nodiscard]] uint32_t* InitializeRamFramebuffer() noexcept;

}  // namespace XOS::MiniOS::Detail

#endif
