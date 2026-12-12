/** Verify exact-size planes and the scalar and SIMD pixel conversion paths. */
#include <components/capture/pixels.h>

#include <cmath>
#include <cstdio>

namespace {

using namespace XOS::Capture;

bool TestNativePixels() {
    using Detail::ConvertPixels;
    using Detail::PixelFormat;

    // The last row ends at its last pixel, as with an Android Image plane.
    const std::array<std::uint8_t, 11> y{126, 126, 126, 0, 126, 126, 126, 0, 126, 126, 126};
    const std::array<std::uint8_t, 5> u{96, 96, 0, 96, 96};
    const std::array<std::uint8_t, 5> v{160, 160, 0, 160, 160};
    const std::array<std::uint8_t, 10> uv{96, 160, 96, 160, 0, 0, 96, 160, 96, 160};
    const std::array<std::uint8_t, 10> vu{160, 96, 160, 96, 0, 0, 160, 96, 160, 96};
    auto planar = Detail::AllocateFrame(3, 3);
    auto nv12 = Detail::AllocateFrame(3, 3);
    auto nv21 = Detail::AllocateFrame(3, 3);
    if (!ConvertPixels(planar, PixelFormat::I420, {y.data(), u.data(), v.data()}, {4, 3, 3}) ||
        !ConvertPixels(nv12, PixelFormat::NV12, {y.data(), uv.data()}, {4, 6}) ||
        !ConvertPixels(nv21, PixelFormat::NV21, {y.data(), vu.data()}, {4, 6}) ||
        ConvertPixels(nv21, PixelFormat::NV21, {y.data(), vu.data()}, {4, 3})) {
        return false;
    }
    for (std::size_t i = 0; i < planar.bgra_.size(); i += 4) {
        for (std::size_t channel = 0; channel < 3; ++channel) {
            const auto value = planar.bgra_[i + channel];
            if (std::abs(value - nv12.bgra_[i + channel]) > 2 || std::abs(value - nv21.bgra_[i + channel]) > 2) {
                return false;
            }
        }
        if (planar.bgra_[i + 2] <= planar.bgra_[i] ||
            planar.bgra_[i + 3] != 255 || nv12.bgra_[i + 3] != 255 || nv21.bgra_[i + 3] != 255) {
            return false;
        }
    }
    const std::array<std::uint8_t, 12> rgba{1, 2, 3, 4, 0, 0, 0, 0, 5, 6, 7, 8};
    auto packed = Detail::AllocateFrame(1, 2);
    return ConvertPixels(packed, PixelFormat::RGBA, {rgba.data()}, {8}) &&
        packed.bgra_ == std::vector<std::uint8_t>{3, 2, 1, 255, 7, 6, 5, 255};
}

// Use independent floating-point color equations, including out-of-gamut values.
bool Check420(int width, bool full, int uStep, int vStep) {
    constexpr int height = 3;
    const int chroma = (width + 1) / 2;
    const int uStride = (chroma - 1) * uStep + 1;
    const int vStride = (chroma - 1) * vStep + 1;
    std::vector<std::uint8_t> y(width * height), u(uStride * 2), v(vStride * 2);
    for (int i = 0; i < width * height; ++i) {
        y[i] = static_cast<std::uint8_t>(i * 59 + 16);
    }
    for (int i = 0; i < chroma * 2; ++i) {
        u[(i / chroma) * uStride + (i % chroma) * uStep] = static_cast<std::uint8_t>(i * 83 + 128);
        v[(i / chroma) * vStride + (i % chroma) * vStep] = static_cast<std::uint8_t>(i * 47 + 128);
    }
    auto image = Detail::AllocateFrame(width, height);
    if (!Detail::ConvertPixels(image, Detail::PixelFormat::I420, {y.data(), u.data(), v.data()},
            {width, uStride, vStride}, full, uStep, vStep)) {
        return false;
    }
    const double kr = width >= 1280 ? 0.2126 : 0.299;
    const double kb = width >= 1280 ? 0.0722 : 0.114;
    const double scale = full ? 1.0 : 255.0 / 224;
    for (int i = 0; i < width * height; ++i) {
        const int row = (i / width) / 2;
        const int col = (i % width) / 2;
        const double luma = full ? y[i] : (y[i] - 16) * 255.0 / 219;
        const double b = luma + (u[row * uStride + col * uStep] - 128) * scale * 2 * (1 - kb);
        const double r = luma + (v[row * vStride + col * vStep] - 128) * scale * 2 * (1 - kr);
        const double g = (luma - kb * b - kr * r) / (1 - kr - kb);
        const double expected[] = {b, g, r};
        for (int c = 0; c < 3; ++c) {
            const int value = static_cast<int>(std::round(std::clamp(expected[c], 0.0, 255.0)));
            if (std::abs(value - image.bgra_[i * 4 + c]) > 1 || image.bgra_[i * 4 + 3] != 255) {
                std::printf("Color mismatch at width %d pixel %d channel %d\n", width, i, c);
                return false;
            }
        }
    }
    return true;
}

bool CheckBounds() {
    auto frame = Detail::AllocateFrame(17, 1);
    const std::array<std::uint8_t, 17> y{};
    const std::array<std::uint8_t, 18> uv{};
    const std::array<const std::uint8_t*, 4> planes{y.data(), uv.data(), uv.data() + 1};
    using Detail::ConvertPixels;
    using Detail::PixelFormat;
    if (!ConvertPixels(frame, PixelFormat::I420, planes, {17, 18, 17}, false, 2, 2) ||
        ConvertPixels(frame, PixelFormat::I420, planes, {17, 18, 16}, false, 2, 2) ||
        ConvertPixels(frame, PixelFormat::I420, planes, {17, 18, 17}, false, 0, 2) ||
        ConvertPixels(frame, PixelFormat::I420, planes, {17, 18, 17}, false, INT32_MAX, 1) ||
        ConvertPixels(frame, PixelFormat::NV12, planes, {16, 18}) ||
        ConvertPixels(frame, PixelFormat::NV21, planes, {17, 17})) {
        return false;
    }
    std::array<std::uint8_t, 69> input{};
    for (int i = 1; i < 69; ++i) {
        input[i] = static_cast<std::uint8_t>(i);
    }
    if (!ConvertPixels(frame, PixelFormat::BGRA, {input.data() + 1}, {68})) {
        return false;
    }
    for (int i = 0; i < 68; ++i) {
        if (frame.bgra_[i] != (i % 4 == 3 ? 255 : i + 1)) {
            return false;
        }
    }
    return true;
}

}  // namespace

int main() {
    if (!CheckBounds() || !TestNativePixels()) {
        return 1;
    }
    for (int width : {1, 2, 15, 16, 17, 31, 32, 33, 1279, 1280, 1281, 1920}) {
        for (bool full : {false, true}) {
            if (!Check420(width, full, 1, 1) || !Check420(width, full, 2, 2) || !Check420(width, full, 3, 1)) {
                return 1;
            }
        }
    }
    std::puts("Capture pixel checks passed");
    return 0;
}
