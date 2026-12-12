/** Measure conversion only, with caller-owned buffers and no live device. */
#include <components/capture/pixels.h>

#include <algorithm>
#include <array>
#include <cstdio>

using namespace XOS::Capture;
using Detail::PixelFormat;

int main() {
    constexpr int width = 1920;
    constexpr int height = 1080;
    constexpr int pixels = width * height;
    VideoFrame frame{width, height, {}, std::vector<std::uint8_t>(pixels * 4)};
    std::vector<std::uint8_t> input(pixels * 4);
    for (std::size_t i = 0; i < input.size(); ++i) {
        input[i] = static_cast<std::uint8_t>((i * 73) ^ (i >> 8));
    }
    const auto measure = [&](const char* name, PixelFormat format, std::array<int, 4> strides) {
        std::array<double, 51> times{};
        unsigned checksum = 0;
        for (int i = -5; i < static_cast<int>(times.size()); ++i) {
            const auto start = Clock::now();
            if (!Detail::ConvertPixels(frame, format,
                    {input.data(), input.data() + pixels, input.data() + pixels * 5 / 4}, strides)) {
                return false;
            }
            const auto elapsed = Clock::now() - start;
            if (i >= 0) {
                times[i] = std::chrono::duration<double, std::milli>(elapsed).count();
                checksum += frame.bgra_[i * 12347];
            }
        }
        std::sort(times.begin(), times.end());
        std::printf("%s 1080p median %.3f ms, p95 %.3f ms, checksum %u\n",
            name, times[times.size() / 2], times[48], checksum);
        return true;
    };
    return measure("BGRA", PixelFormat::BGRA, {width * 4}) &&
        measure("RGBA", PixelFormat::RGBA, {width * 4}) &&
        measure("NV12", PixelFormat::NV12, {width, width}) &&
        measure("I420", PixelFormat::I420, {width, width / 2, width / 2}) ? 0 : 1;
}
