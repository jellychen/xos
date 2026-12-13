/**
 * @file test-font.h
 * @brief In-memory glyphs shared by the raster and device conformance suites.
 */

#ifndef XOS_PICASSO_BENCHMARK_TEST_FONT_H
#define XOS_PICASSO_BENCHMARK_TEST_FONT_H

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

namespace XOS::Picasso::Benchmark {

/**
 * @brief Creates a minimal in-memory TrueType fixture with simple and composite glyphs.
 * @return sfnt directory with character mapping, metrics and outline data.
 */
[[nodiscard]] inline std::vector<std::uint8_t> MakeTestFont() {
    /*
     * Write big-endian fields directly so the fixture requires no platform files.
     */
    constexpr std::size_t     kTables = 7;
    std::vector<std::uint8_t> bytes(12 + 16 * kTables);

    /**
     * @brief Writes a big-endian field into the synthetic TrueType font.
     * @details Store size bytes of value at the indicated byte position in target.
     */
    const auto write = [](auto& target, std::size_t position, std::uint32_t value, unsigned size) {
        for (unsigned byte = 0; byte < size; ++byte) {
            target[position + byte] = static_cast<std::uint8_t>(value >> (8 * (size - 1 - byte)));
        }
    };
    write(bytes, 0, 0x00010000, 4);
    write(bytes, 4, kTables, 2);
    std::size_t entry = 12;

    /**
     * @brief Appends one sfnt table and records its extent and tag in the directory.
     * @details Append the table bytes after writing the four-byte tag and offset.
     */
    const auto append = [&bytes, &entry, &write](
                            std::string_view tag, std::span<const std::uint8_t> table) {
        std::ranges::copy(tag, bytes.begin() + static_cast<std::ptrdiff_t>(entry));
        write(bytes, entry + 8, static_cast<std::uint32_t>(bytes.size()), 4);
        write(bytes, entry + 12, static_cast<std::uint32_t>(table.size()), 4);
        bytes.insert(bytes.end(), table.begin(), table.end());
        entry += 16;
    };
    std::array<std::uint8_t, 54> head{};
    std::array<std::uint8_t, 36> horizontal{};
    std::array<std::uint8_t, 6>  maximum{};
    std::array<std::uint8_t, 8>  metrics{};
    write(head, 18, 1000, 2);
    write(horizontal, 4, 750, 2);
    write(horizontal, 6, static_cast<std::uint16_t>(-250), 2);
    write(horizontal, 34, 1, 2);
    write(maximum, 4, 3, 2);
    write(metrics, 0, 1000, 2);
    append("head", head);
    append("hhea", horizontal);
    append("maxp", maximum);
    append("hmtx", metrics);

    /*
     * Use a Unicode full-range cmap. A and a supplementary scalar map to glyphs 1 and 2.
     */
    std::array<std::uint8_t, 52> cmap{};
    write(cmap, 2, 1, 2);
    write(cmap, 4, 3, 2);
    write(cmap, 6, 10, 2);
    write(cmap, 8, 12, 4);
    write(cmap, 12, 12, 2);
    write(cmap, 16, 40, 4);
    write(cmap, 24, 2, 4);
    write(cmap, 28, 65, 4);
    write(cmap, 32, 65, 4);
    write(cmap, 36, 1, 4);
    write(cmap, 40, 0x10400, 4);
    write(cmap, 44, 0x10400, 4);
    write(cmap, 48, 2, 4);
    append("cmap", cmap);

    /*
     * Glyph 0 is empty, glyph 1 is a triangle, and glyph 2 scales glyph 1
     * by one half and translates its origin by 250 units on the x axis.
     */
    constexpr std::array<std::uint8_t, 8>  locations{0, 0, 0, 0, 0, 12, 0, 22};
    constexpr std::array<std::uint8_t, 44> glyphs{
        0,    1,    0, 0,   0,   0,    3, 232, 3, 232, 0,   2, 0,  0, 0x31,
        0x21, 0x01, 3, 232, 252, 24,   3, 232, 0, 255, 255, 0, 0,  0, 0,
        0,    0,    0, 0,   0,   0x0b, 0, 1,   0, 250, 0,   0, 32, 0,
    };
    append("loca", locations);
    append("glyf", glyphs);
    return bytes;
}

}

#endif
