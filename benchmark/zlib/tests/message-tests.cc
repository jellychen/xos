/**
 * @file message-tests.cc
 * @brief Verify RPC block boundaries, size accounting and independent wire fixtures.
 */

#include "components/zlib/zlib.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <random>
#include <stdexcept>

namespace {

using namespace XOS::Zlib;

/**
 * @brief Check a test invariant even in release builds.
 * @param value Condition that must hold.
 * @param message Failure description.
 * @throws std::runtime_error If the condition fails.
 */
void Require(bool value, const char* message) {
    if (!value) {
        throw std::runtime_error(message);
    }
}

/**
 * @brief Check owned, preallocated and length-only paths against a complete message.
 * @param format Codec under test.
 * @param input Message including possible embedded nulls.
 * @param fast Choose the speed-oriented encoder.
 * @throws std::exception On a failed codec invariant.
 */
void RoundTrip(Format format, const Buffer& input, bool fast) {
    auto       encoded = fast ? CompressFast(input, format) : Compress(input, format);
    const auto hint    = EstimateDecompressedSize(encoded, format);
    if (format == Format::SNAPPY || (format == Format::LZ4 && !input.empty())) {
        Require(hint == input.size(), "missing message length");
    } else {
        Require(!hint, "unexpected length hint");
    }
    Require(
        MeasureDecompressedSize(encoded, format, input.size()) == input.size(), "message length");
    Require(Decompress(encoded, format, input.size()) == input, "owned output");
    Require(std::ranges::equal(AsBytes(DecompressText(encoded, format)), input), "string output");
    Buffer guarded(input.size() + 2, 0x5a);
    auto   destination = std::span(guarded).subspan(1, input.size());
    Require(DecompressInto(encoded, destination, format) == input.size(), "preallocated count");
    Require(std::ranges::equal(destination, input), "preallocated output");
    if (!input.empty()) {
        const auto limit    = input.size() - 1;
        const auto measured = TryMeasureDecompressedSize(encoded, format, limit);
        const auto decoded  = TryDecompress(encoded, format, limit);
        destination.back()  = 0x9b;
        const auto shorter  = TryDecompressInto(encoded, destination.first(limit), format);
        Require(
            !measured && measured.GetError() == std::errc::no_buffer_space, "measurement limit");
        Require(!decoded && decoded.GetError() == std::errc::no_buffer_space, "decode limit");
        Require(!shorter && shorter.GetError() == std::errc::no_buffer_space, "short span");
        Require(destination.back() == 0x9b, "short span guard");
        const auto overlap = TryDecompressInto(encoded, encoded, format);
        Require(!overlap && overlap.GetError() == std::errc::invalid_argument, "input overlap");
    }
    Require(guarded.front() == 0x5a && guarded.back() == 0x5a, "output guards");
}

/**
 * @brief Require both counting and decoding to reject a broken wire message.
 * @param format Codec under test.
 * @param bytes Independently constructed input.
 * @throws std::runtime_error If malformed bytes were accepted.
 */
void Invalid(Format format, const Buffer& bytes) {
    Require(!TryMeasureDecompressedSize(bytes, format), "accepted malformed length");
    Require(!TryDecompress(bytes, format), "accepted malformed payload");
}

/**
 * @brief Check known blocks from each wire format without using the local encoder.
 * @param format Codec under test.
 * @throws std::exception On a wire or validation mismatch.
 */
void Fixtures(Format format) {
    switch (format) {
    case Format::LZ4: {
        /*
         * Uncompressed block in an independent-block frame without a content size.
         */
        Buffer frame{
            4, 0x22, 0x4d, 0x18, 0x60, 0x40, 0x82, 3, 0, 0, 0x80, 'p', 'e', 't', 0, 0, 0, 0};
        Require(!EstimateDecompressedSize(frame, format), "optional frame size");
        Require(DecompressText(frame, format) == "pet", "external LZ4 frame");
        frame.pop_back();
        Invalid(format, frame);
        break;
    }
    case Format::LZ4_BLOCK:
        Require(DecompressText(Buffer{0x30, 'p', 'e', 't'}, format) == "pet", "LZ4 literals");
        Invalid(format, {0x20, 'x'});
        Invalid(format, {0x10, 'x', 2, 0});
        break;
    case Format::SNAPPY:
        Require(
            DecompressText(Buffer{6, 8, 'p', 'e', 't', 10, 3, 0}, format) == "petpet",
            "Snappy copy");
        Invalid(format, {3, 8, 'p'});
        Invalid(format, {0x80});
        break;
    case Format::LZF:
        Require(DecompressText(Buffer{2, 'p', 'e', 't', 0x20, 2}, format) == "petpet", "LZF copy");
        Require(
            DecompressText(Buffer{0, 'a', 0xe0, 0xff, 0}, format) == std::string(265, 'a'),
            "LZF overlap");
        Invalid(format, {0xe0});
        Invalid(format, {0x20, 0});
        Invalid(format, {3, 'x'});
        break;
    default: throw std::logic_error("missing wire fixture");
    }
}

}  // namespace

/**
 * @brief Exercise small messages, block boundaries and history wraparound.
 * @return Zero if all linked codecs pass.
 */
int main() {
    std::mt19937 generator(41);
    for (const auto format : {Format::LZ4, Format::LZ4_BLOCK, Format::SNAPPY, Format::LZF}) {
        if (GetFormatSupport(format) != XOS::SystemSupport::SUPPORTED) {
            continue;
        }
        try {
            Fixtures(format);
            for (const auto length :
                 {0, 1, 2, 3, 15, 31, 32, 33, 264, 8192, 65535, 65536, 65537, 196613}) {
                Buffer input(length);
                std::ranges::generate(
                    input, [&] { return static_cast<std::uint8_t>(generator()); });
                RoundTrip(format, input, false);
                for (std::size_t index = 0; index < input.size(); ++index) {
                    input[index] = static_cast<std::uint8_t>(index % 17);
                }
                RoundTrip(format, input, true);
            }
        } catch (const std::exception& error) {
            std::fprintf(stderr, "Format %d failed: %s\n", static_cast<int>(format), error.what());
            return 1;
        }
    }
    return 0;
}
