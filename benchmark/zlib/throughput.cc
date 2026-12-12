/**
 * @file throughput.cc
 * @brief Compare whole-buffer compression and decoding costs on reproducible inputs.
 */

#include "components/zlib/zlib.h"

#include <algorithm>
#include <array>
#include <ctime>
#include <cstdio>
#include <random>
#include <stdexcept>

namespace {

using namespace XOS::Zlib;

/**
 * @brief Time batches of operations after warming the codec and allocator.
 * @tparam Operation Callable returning a size that depends on the codec result.
 * @param name Name of the API being measured.
 * @param operation Work performed in each iteration.
 */
template <class Operation>
void Report(const char* name, Operation operation) {
    const auto            expected   = operation();
    std::size_t           iterations = 1;
    std::array<double, 5> samples{};
    for (auto& sample : samples) {
        /*
         * Amortize timer overhead on short messages and bound work on slow encoders.
         */
        for (;;) {
            const auto  start = std::clock();
            std::size_t total = 0;
            for (std::size_t index = 0; index < iterations; ++index) {
                total += operation();
            }
            const auto elapsed = (std::clock() - start) * 1e6 / CLOCKS_PER_SEC;
            if (total != expected * iterations) {
                throw std::runtime_error("inconsistent output length");
            }
            if (elapsed >= 8000 || iterations >= 65536) {
                sample = elapsed / iterations;
                break;
            }
            iterations *= 2;
        }
    }
    std::ranges::sort(samples);
    std::printf(" %s=%.3f", name, samples[samples.size() / 2]);
}

/**
 * @brief Check round trips and report median microseconds per call.
 * @param name Codec name.
 * @param format Codec to exercise.
 * @param dataset Description of the payload.
 * @param input Input kept outside timed batches.
 */
void Measure(const char* name, Format format, const char* dataset, const Buffer& input) {
    const auto compressed = Compress(input, format);
    const auto fast       = CompressFast(input, format);
    Buffer     output(input.size());
    if (Decompress(fast, format) != input || Decompress(compressed, format) != input ||
        DecompressInto(compressed, output, format) != input.size() || output != input ||
        MeasureDecompressedSize(compressed, format) != input.size() ||
        !std::ranges::equal(AsBytes(DecompressText(compressed, format)), input)) {
        throw std::runtime_error("round trip failed");
    }

    std::printf("%s %s bytes=%zu encoded=%zu", name, dataset, input.size(), compressed.size());
    Report("encode", [&] { return Compress(input, format).size(); });
    std::printf(" fast_bytes=%zu", fast.size());
    Report("fast", [&] { return CompressFast(input, format).size(); });
    Report("decode", [&] { return Decompress(compressed, format).size(); });
    Report("into", [&] { return DecompressInto(compressed, output, format); });
    Report("text", [&] { return DecompressText(compressed, format).size(); });
    Report("measure", [&] { return MeasureDecompressedSize(compressed, format); });
    std::puts("");
    std::fflush(stdout);
}

}  // namespace

/**
 * @brief Exercise short messages and large compressible and incompressible buffers.
 * @return Zero after all available formats pass the round-trip checks.
 */
int main() {
    constexpr std::size_t      kSize   = 1024 * 1024;
    constexpr std::string_view kRecord = "task=upload id=1943 path=/images/a.jpg status=200\n";
    Buffer                     records(kSize);
    Buffer                     noise(kSize);
    std::mt19937               generator(41);
    for (std::size_t index = 0; index < kSize; ++index) {
        records[index] = static_cast<std::uint8_t>(kRecord[index % kRecord.size()]);
        noise[index]   = static_cast<std::uint8_t>(generator());
    }
    const Buffer         message(records.begin(), records.begin() + 128);
    constexpr std::array kFormats{
        Format::GZIP,
        Format::ZLIB,
        Format::DEFLATE_RAW,
        Format::BROTLI,
        Format::ZSTD,
        Format::LZ4,
        Format::LZ4_BLOCK,
        Format::SNAPPY,
        Format::LZF};
    constexpr std::array kNames{
        "gzip", "zlib", "raw", "brotli", "zstd", "lz4", "lz4-block", "snappy", "lzf"};
    std::puts("Median CPU microseconds per call (5 batches)");
    for (std::size_t index = 0; index < kFormats.size(); ++index) {
        const auto format = kFormats[index];
        if (GetFormatSupport(format) == XOS::SystemSupport::SUPPORTED) {
            Measure(kNames[index], format, "message", message);
            Measure(kNames[index], format, "records", records);
            Measure(kNames[index], format, "noise", noise);
        }
    }
}
