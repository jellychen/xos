/**
 * @file pixels.cc
 * @brief Converts native camera and screen planes into owned BGRA frames.
 */

#include "pixels.h"

#include <limits>

#if defined(__ARM_NEON)
#include <arm_neon.h>
#endif

namespace XOS::Capture::Detail {
namespace {

// BT.601 and BT.709 inverse matrices in Q13. Y is biased by 16 for video range.
// Each chroma sample belongs to a 2x2 block, including incomplete edge blocks.
struct Matrix {
    int y, bu, gu, gv, rv;
};
constexpr Matrix k601[] = {{9539, 16525, -3209, -6660, 13075}, {8192, 14516, -2819, -5850, 11485}};
constexpr Matrix k709[] = {{9539, 17305, -1747, -4366, 14686}, {8192, 15201, -1535, -3835, 12901}};

bool ValidPlane(const std::uint8_t* plane, int stride, int rows, std::int64_t rowBytes) {
    return plane && stride >= rowBytes &&
        static_cast<std::uint64_t>(rows - 1) * stride + rowBytes <= std::numeric_limits<std::size_t>::max();
}

// Keep six fractional bits in the channel sums, matching NEON's rounded multiply.
inline int Scale(int value, int coefficient) {
    return (value * coefficient + 64) >> 7;
}

inline std::uint8_t Channel(int value) {
    return static_cast<std::uint8_t>(std::clamp((value + 32) >> 6, 0, 255));
}

#if defined(__ARM_NEON)
inline int16x8_t Center(uint8x8_t values) {
    return vreinterpretq_s16_u16(vshll_n_u8(veor_u8(values, vdup_n_u8(128)), 8));
}

inline uint8x16_t Combine(int16x8_t even, int16x8_t odd, int16x8_t color) {
    const auto low = vqrshrun_n_s16(vqaddq_s16(even, color), 6);
    const auto high = vqrshrun_n_s16(vqaddq_s16(odd, color), 6);
    const auto pair = vzip_u8(low, high);
    return vcombine_u8(pair.val[0], pair.val[1]);
}
#endif

void ConvertRow(std::uint8_t* dest, int width, const std::uint8_t* y, const std::uint8_t* u,
    const std::uint8_t* v, int uStep, int vStep, const Matrix& m, int bias) {
    int x = 0;
#if defined(__ARM_NEON)
    if (uStep == vStep && uStep <= 2) {
        // A stepped plane may end on its last useful byte. Leave the final group
        // to the bounded scalar loop if a 16-byte load would read the next byte.
        const int limit = width - (uStep == 2 ? 1 : 0);
        for (; x + 16 <= limit; x += 16) {
            const auto blue = Center(uStep == 1 ? vld1_u8(u + x / 2) : vld2_u8(u + x).val[0]);
            const auto red = Center(vStep == 1 ? vld1_u8(v + x / 2) : vld2_u8(v + x).val[0]);
            const auto luma = vld2_u8(y + x);
            const auto even = vaddq_s16(vqrdmulhq_n_s16(Center(luma.val[0]), m.y), vdupq_n_s16(bias));
            const auto odd = vaddq_s16(vqrdmulhq_n_s16(Center(luma.val[1]), m.y), vdupq_n_s16(bias));
            const auto green = vaddq_s16(vqrdmulhq_n_s16(blue, m.gu), vqrdmulhq_n_s16(red, m.gv));
            uint8x16x4_t bgra;
            bgra.val[0] = Combine(even, odd, vqrdmulhq_n_s16(blue, m.bu));
            bgra.val[1] = Combine(even, odd, green);
            bgra.val[2] = Combine(even, odd, vqrdmulhq_n_s16(red, m.rv));
            bgra.val[3] = vdupq_n_u8(255);
            vst4q_u8(dest + x * 4, bgra);
        }
    }
#endif
    for (; x < width; x += 2) {
        const int blue = u[(x / 2) * uStep] - 128;
        const int red = v[(x / 2) * vStep] - 128;
        const int b = Scale(blue, m.bu) + bias;
        const int g = Scale(blue, m.gu) + Scale(red, m.gv) + bias;
        const int r = Scale(red, m.rv) + bias;
        const auto store = [&](int col) {
            const int luma = Scale(y[col] - 128, m.y);
            dest[col * 4] = Channel(luma + b);
            dest[col * 4 + 1] = Channel(luma + g);
            dest[col * 4 + 2] = Channel(luma + r);
            dest[col * 4 + 3] = 255;
        };
        store(x);
        if (x + 1 < width) {
            store(x + 1);
        }
    }
}

}  // namespace

bool ConvertPixels(VideoFrame& frame, PixelFormat format,
    const std::array<const std::uint8_t*, 4>& planes, const std::array<int, 4>& strides,
    bool fullRange, int uStep, int vStep) {
    if (!ValidFrame(frame)) {
        return false;
    }
    const int width = frame.width_;
    const int height = frame.height_;
    const int rowBytes = width * 4;
    if (format == PixelFormat::BGRA || format == PixelFormat::RGBA) {
        if (!ValidPlane(planes[0], strides[0], height, rowBytes)) {
            return false;
        }
        for (int row = 0; row < height; ++row) {
            const auto* source = planes[0] + static_cast<std::size_t>(row) * strides[0];
            auto* target = frame.bgra_.data() + static_cast<std::size_t>(row) * rowBytes;
            if (format == PixelFormat::BGRA) {
                CopyOpaqueBgra(target, source, width);
            } else {
                for (int col = 0; col < rowBytes; col += 4) {
                    target[col] = source[col + 2];
                    target[col + 1] = source[col + 1];
                    target[col + 2] = source[col];
                    target[col + 3] = 255;
                }
            }
        }
        return true;
    }
    if (!ValidPlane(planes[0], strides[0], height, width)) {
        return false;
    }
    const int cols = (width + 1) / 2;
    const int rows = (height + 1) / 2;
    const auto* u = planes[1];
    const auto* v = planes[2];
    int vStride = strides[2];
    if (format == PixelFormat::NV12 || format == PixelFormat::NV21) {
        if (!ValidPlane(u, strides[1], rows, cols * 2)) {
            return false;
        }
        v = u + 1;
        if (format == PixelFormat::NV21) {
            std::swap(u, v);
        }
        uStep = vStep = 2;
        vStride = strides[1];
    } else if (format != PixelFormat::I420 || uStep < 1 || vStep < 1 ||
        !ValidPlane(u, strides[1], rows, std::int64_t(cols - 1) * uStep + 1) ||
        !ValidPlane(v, vStride, rows, std::int64_t(cols - 1) * vStep + 1)) {
        return false;
    }
    const auto& matrix = (width >= 1280 ? k709 : k601)[fullRange];
    const int bias = Scale(fullRange ? 128 : 112, matrix.y);
    for (std::size_t row = 0; row < static_cast<std::size_t>(height); ++row) {
        ConvertRow(frame.bgra_.data() + row * rowBytes, width, planes[0] + row * strides[0],
            u + row / 2 * strides[1], v + row / 2 * vStride, uStep, vStep, matrix, bias);
    }
    return true;
}

}  // namespace XOS::Capture::Detail
