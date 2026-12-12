/**
 * @file fill.cc
 * @brief Solid CPU pixel fills with bounded vector stores.
 */

#include "fill.h"
#include "composite-opt.h"
#include "raster-sme.h"

#include <algorithm>

#if defined(XOS_PICASSO_CAN_NEON)
#include <arm_neon.h>
#elif defined(XOS_PICASSO_CAN_SSE2)
#include <emmintrin.h>
#elif defined(XOS_PICASSO_CAN_WASM)
#include <wasm_simd128.h>
#endif
#if defined(__APPLE__) && (defined(XOS_PICASSO_CAN_NEON) || defined(XOS_PICASSO_CAN_SSE2))
#include <string.h>
#endif

#if defined(XOS_PICASSO_PARALLEL_FILL) && defined(XOS_PICASSO_CAN_NEON)
#include "fill-workers.h"
#endif

namespace XOS::Picasso::Detail {

#if defined(XOS_PICASSO_CAN_RASTER_SME)
namespace {

/**
 * @brief Keeps short or narrow writes on the baseline kernel to amortize streaming-mode entry.
 * @param width Visible pixels in one row.
 * @param height Visible rows of the rectangle.
 * @return Whether the streaming kernel can process this draw efficiently on the host.
 */
bool UseStreamingStores(std::size_t width, std::size_t height) noexcept {
    constexpr std::size_t kMinimumWords = 32768;
    return width >= 64 && width * height >= kMinimumWords && SupportsRasterSme();
}

}
#endif

#if defined(XOS_PICASSO_PARALLEL_FILL) && defined(XOS_PICASSO_CAN_NEON)
namespace {

/**
 * @brief Borrows one destination and one repeated native word for a synchronous fill.
 */
struct FillJob {
    /**
     * @brief First writable pixel of the rectangle.
     */
    std::uint32_t* pixels_;
    /**
     * @brief Word distance between row starts.
     */
    std::size_t stride_;
    /**
     * @brief Visible words per row.
     */
    std::size_t width_;
    /**
     * @brief Replicated native pixel.
     */
    std::uint32_t value_;

    /**
     * @brief Repeated source row, or null for a constant color.
     */
    const std::uint32_t* source_ = nullptr;
};

/**
 * @brief Fills the assigned rows without loading or changing any padding.
 * @param context Published fill parameters.
 * @param first First writable row.
 * @param end Exclusive final row.
 */
void WriteRows(void* context, std::size_t first, std::size_t end) noexcept {
    const auto& job = *static_cast<const FillJob*>(context);
    if (job.source_) {
        for (auto y = first; y < end; ++y) {
            std::copy_n(job.source_, job.width_, job.pixels_ + y * job.stride_);
        }
    } else if (job.width_ == job.stride_) {
        memset_pattern4(
            job.pixels_ + first * job.stride_, &job.value_, (end - first) * job.width_ * 4);
    } else {
        for (auto y = first; y < end; ++y) {
            memset_pattern4(job.pixels_ + y * job.stride_, &job.value_, job.width_ * 4);
        }
    }
}

}
#endif

/**
 * @brief Fills short runs in place and aligns wider writes to 64-byte blocks.
 * @param output Contiguous destination, aligned at least for a native word.
 * @param color Pixel to replicate.
 */
void FillPixels(std::span<std::uint32_t> output, std::uint32_t color) noexcept {
#if defined(__APPLE__) && (defined(XOS_PICASSO_CAN_NEON) || defined(XOS_PICASSO_CAN_SSE2))
    /*
     * The system pattern writer handles wide, strided UI scanlines efficiently.
     * Keeping small runs local avoids crossing the library boundary for each row.
     */

    if (output.size() >= 512) {
        memset_pattern4(output.data(), &color, output.size_bytes());
        return;
    }
#endif
#if defined(XOS_PICASSO_CAN_NEON) || defined(XOS_PICASSO_CAN_SSE2) || defined(XOS_PICASSO_CAN_WASM)
    if (output.size() >= 16) {
#if defined(XOS_PICASSO_CAN_NEON)
        const auto value = vdupq_n_u32(color);

        /**
         * @brief Stores four words at a possibly unaligned destination.
         */
        const auto store = [&](std::uint32_t* p) { vst1q_u32(p, value); };
#elif defined(XOS_PICASSO_CAN_SSE2)
        const auto value = _mm_set1_epi32(static_cast<int>(color));

        /**
         * @brief Stores four words at a possibly unaligned destination.
         */
        const auto store = [&](std::uint32_t* p) {
            _mm_storeu_si128(reinterpret_cast<__m128i*>(p), value);
        };
#else
        const auto value = wasm_i32x4_splat(static_cast<int>(color));

        /**
         * @brief Stores four words at a possibly unaligned destination.
         */
        const auto store = [&](std::uint32_t* p) { wasm_v128_store(p, value); };
#endif
        /**
         * @brief Fills a cache-line-sized block contained entirely in the requested span.
         */
        const auto block = [&](std::uint32_t* p) {
            store(p);
            store(p + 4);
            store(p + 8);
            store(p + 12);
        };
        auto*      p   = output.data();
        const auto end = p + output.size();
        block(p);
        const auto bytes = reinterpret_cast<std::uintptr_t>(p) & 63;
        p += (64 - bytes) / sizeof(*p);
        while (end - p >= 16) {
            block(p);
            p += 16;
        }
        if (p != end) {
            block(end - 16);
        }
        return;
    }
#endif
    std::ranges::fill(output, color);
}

/**
 * @brief Copies an opaque or source-replacement row into independent visible destination rows.
 * @param output Writable pixels starting at the first destination column.
 * @param stride Word distance between destination rows.
 * @param row Immutable source pixels, disjoint from the target.
 * @param height Number of destination rows.
 */
void RepeatPixelRow(
    std::span<std::uint32_t>       output,
    std::size_t                    stride,
    std::span<const std::uint32_t> row,
    std::size_t                    height) noexcept {
    if (row.empty() || height == 0) {
        return;
    }
#if defined(XOS_PICASSO_PARALLEL_FILL) && defined(XOS_PICASSO_CAN_NEON)
    if (height >= 4 && row.size() * height >= 16384) {
        FillJob job{output.data(), stride, row.size(), 0, row.data()};
        if (TryParallelFill(height, &job, WriteRows)) {
            return;
        }
    }
#endif
#if defined(XOS_PICASSO_CAN_RASTER_SME)
    if (UseStreamingStores(row.size(), height)) {
        WriteRasterSme(output.data(), stride, row.data(), row.size(), height, 0);
        return;
    }
#endif
    for (std::size_t y = 0; y < height; ++y) {
        std::ranges::copy(row, output.begin() + y * stride);
    }
}

/**
 * @brief Fills a strided rectangle, keeping every padding word unchanged.
 * @param output Storage starting at the first pixel of the rectangle.
 * @param stride Distance in words between adjacent rows.
 * @param width Visible columns.
 * @param height Visible rows.
 * @param color Replicated native pixel.
 */
void FillPixelRows(
    std::span<std::uint32_t> output,
    std::size_t              stride,
    std::size_t              width,
    std::size_t              height,
    std::uint32_t            color) noexcept {
    if (!height || !width) {
        return;
    }
#if defined(XOS_PICASSO_PARALLEL_FILL) && defined(XOS_PICASSO_CAN_NEON)
    /*
     * Narrow column fragments share cache lines with following draws. Keeping small tiles on
     * the caller avoids migrating their lines to a helper before the next blend.
     */
    if (height >= 4 && width * height >= (width < 128 ? 16384u : 4096u)) {
        FillJob job{output.data(), stride, width, color};
        if (TryParallelFill(height, &job, WriteRows)) {
            return;
        }
    }
#endif
#if defined(XOS_PICASSO_CAN_RASTER_SME)
    if (UseStreamingStores(width, height)) {
        WriteRasterSme(output.data(), stride, nullptr, width, height, color);
        return;
    }
#endif
    if (stride == width) {
        FillPixels(output.first(width * height), color);
    } else {
        for (std::size_t y = 0; y < height; ++y) {
            FillPixels(output.subspan(y * stride, width), color);
        }
    }
}

}
