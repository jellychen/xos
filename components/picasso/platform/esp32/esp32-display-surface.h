/**
 * @file esp32-display-surface.h
 * @brief Connects the software canvas to an ESP32 RGB565 panel transport.
 */

#ifndef XOS_PICASSO_PLATFORM_ESP32_ESP32_DISPLAY_SURFACE_H
#define XOS_PICASSO_PLATFORM_ESP32_ESP32_DISPLAY_SURFACE_H

#include "../../core/window-surface.h"

namespace XOS::Picasso {

/**
 * @brief Synchronously presents RGB565 pixels using a caller's ESP32 panel driver.
 * @details The caller owns the transfer buffer and may place it in DMA-capable memory.
 * A submit callback using asynchronous DMA must wait for completion before returning.
 */
class Esp32DisplaySurface final : public WindowSurface {
public:

    /**
     * @brief Receives the panel context and the valid RGB565 pixels for one extent.
     */
    using Submit =
        void (*)(void* context, std::span<const std::uint16_t> pixels, int width, int height);

    /**
     * @brief Configures a full panel or tile-sized CPU display target.
     * @param width Number of pixels per transfer row.
     * @param height Number of transfer rows.
     * @param transfer Caller-owned tightly packed RGB565 buffer.
     * @param context Optional driver data passed to submit.
     * @param submit Synchronous pixel-submission callback.
     */
    Esp32DisplaySurface(
        int                      width,
        int                      height,
        std::span<std::uint16_t> transfer,
        void*                    context,
        Submit                   submit);

    /**
     * @brief Returns the fixed transfer extent.
     * @return Width and height in pixels.
     */
    [[nodiscard]] std::pair<int, int> PixelSize() const override;

    /**
     * @brief Reports the adapter's current packed pixel encoding.
     * @return Configured output format.
     */
    [[nodiscard]] std::optional<PixelFormat> OutputFormat() const noexcept override;

    /**
     * @brief Reports the external stride in use.
     * @return Output row byte stride.
     */
    [[nodiscard]] std::optional<std::size_t> OutputRowBytes() const override;

    /**
     * @brief Converts the current raster and submits it to the panel driver.
     * @param image Complete frame or tile matching the transfer extent.
     */
    void Present(const Image& image) override;

private:

    /**
     * @brief Transfer width in panel pixels.
     */
    int width_;

    /**
     * @brief Transfer height in panel pixels.
     */
    int height_;

    /**
     * @brief Borrowed packed RGB565 buffer passed to the panel driver.
     */
    std::span<std::uint16_t> transfer_;

    /**
     * @brief Opaque driver context passed to the submission function.
     */
    void* context_;

    /**
     * @brief Synchronous function that hands the transfer buffer to the panel.
     */
    Submit submit_;
};

}

#endif
