/**
 * @file fill-workers.h
 * @brief Synchronous work sharing for large rectangle fills on Apple silicon desktops.
 */

#ifndef XOS_PICASSO_OPT_FILL_WORKERS_H
#define XOS_PICASSO_OPT_FILL_WORKERS_H

#include "composite-opt.h"

#include <cstddef>

namespace XOS::Picasso::Detail {

/**
 * @brief Offers a large fill to the shared workers; concurrent callers can fall back immediately.
 * @param rows Number of independent rows or word blocks.
 * @param context Borrowed until all participants finish.
 * @param write Writes a nonoverlapping half-open range of rows.
 * @return Whether the complete operation was performed.
 */
[[nodiscard]] bool TryParallelFill(
    std::size_t rows,
    void*       context,
    void (*write)(void*, std::size_t, std::size_t) noexcept) noexcept;

/**
 * @brief Runs a synchronous band operation on eligible large rasters and falls back on the caller.
 * @param width Visible pixels per row.
 * @param height Number of independent rows.
 * @param write Nonthrowing operation receiving the first and exclusive last rows.
 */
template <typename Writer>
void ForPixelRows(std::size_t width, std::size_t height, Writer write) noexcept {
#if defined(XOS_PICASSO_PARALLEL_FILL) && defined(XOS_PICASSO_CAN_NEON)
    constexpr std::size_t kMinimumPixels = 65536;
    if (height >= 4 && width * height >= kMinimumPixels &&
        TryParallelFill(
            height, &write, [](void* context, std::size_t first, std::size_t end) noexcept {
                (*static_cast<Writer*>(context))(first, end);
            })) {
        return;
    }
#else
    static_cast<void>(width);
#endif
    write(0, height);
}

}

#endif
