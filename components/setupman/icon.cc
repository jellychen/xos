/**
 * @file icon.cc
 * @brief Builds Windows and macOS multi-resolution icons from a shared RGBA image.
 */

#include "icon.h"

#include "package.h"

#include <algorithm>
#include <cstdint>
#include <fstream>
#include <memory>

#include <miniz.h>

#define STBI_ONLY_PNG
#define STBI_NO_STDIO
#define STBI_MAX_DIMENSIONS 8192
#define STB_IMAGE_IMPLEMENTATION
#include <stb/stb_image.h>

#define STB_IMAGE_RESIZE_IMPLEMENTATION
#include <stb/stb_image_resize2.h>

namespace XOS::SetupMan::Detail {

namespace {

/**
 * @brief Append one integer field in the required container byte order.
 * @param output Buffer receiving the bytes.
 * @param value Unsigned field value.
 * @param width Byte count of the field.
 * @param bigEndian Select ICNS order instead of ICO order.
 */
void Append(std::string& output, size_t value, int width, bool bigEndian = false) {
    for (int index = 0; index < width; ++index) {
        const auto shift = 8 * (bigEndian ? width - index - 1 : index);
        output.push_back(static_cast<char>(value >> shift));
    }
}

/**
 * @brief Render a square RGBA frame without stretching a rectangular input.
 * @param source Decoded pixels borrowed during resizing.
 * @param width Source width in pixels.
 * @param height Source height in pixels.
 * @param side Destination edge in pixels.
 * @return Owned PNG frame with transparent margins.
 * @throws std::exception On allocation, resampling or encoding failure.
 */
std::string Frame(const unsigned char* source, int width, int height, int side) {
    /*
     * Fit inside a transparent square. Filtering in sRGB with alpha handling
     * avoids dark fringes around partially transparent artwork.
     */
    const auto                 dimension = std::max(width, height);
    const int                  w         = std::max(1, (width * side + dimension / 2) / dimension);
    const int                  h         = std::max(1, (height * side + dimension / 2) / dimension);
    std::vector<unsigned char> pixels(side * side * 4);
    auto* origin = pixels.data() + 4 * ((side - h) / 2 * side + (side - w) / 2);
    Require(
        stbir_resize_uint8_srgb(source, width, height, 0, origin, w, h, side * 4, STBIR_RGBA) !=
            nullptr,
        "Cannot resize PNG icon");

    /*
     * miniz owns the encoded bytes until they have been copied into the frame.
     */
    size_t                                          count = 0;
    const std::unique_ptr<void, decltype(&mz_free)> png(
        tdefl_write_image_to_png_file_in_memory(pixels.data(), side, side, 4, &count), mz_free);
    Require(png != nullptr, "Cannot encode icon frame");
    return {static_cast<const char*>(png.get()), count};
}

/**
 * @brief Emit the little-endian ICO directory followed by PNG frames.
 * @param source Borrowed RGBA image.
 * @param width Original width.
 * @param height Original height.
 * @return Complete Windows icon file.
 * @throws std::exception On encoding failure.
 */
std::string WindowsIcon(const unsigned char* source, int width, int height) {
    /*
     * The directory covers common Windows shell sizes and high-DPI variants.
     */
    constexpr int kSizes[] = {16, 24, 32, 48, 64, 128, 256};
    std::string   header("\0\0\1\0", 4);
    std::string   frames;
    Append(header, std::size(kSizes), 2);
    for (int size : kSizes) {
        /*
         * A zero dimension byte denotes 256. All offsets include the full directory.
         */
        const auto frame = Frame(source, width, height, size);
        Append(header, size % 256, 1);
        Append(header, size % 256, 1);
        Append(header, 0, 2);
        Append(header, 1, 2);
        Append(header, 32, 2);
        Append(header, frame.size(), 4);
        Append(header, 6 + 16 * std::size(kSizes) + frames.size(), 4);
        frames += frame;
    }
    return header + frames;
}

/**
 * @brief Emit big-endian ICNS records for standard and high-resolution displays.
 * @param source Borrowed RGBA image.
 * @param width Original width.
 * @param height Original height.
 * @return Complete Apple icon family.
 * @throws std::exception On encoding failure.
 */
std::string MacIcon(const unsigned char* source, int width, int height) {
    /*
     * ICNS sizes include the eight-byte tag and length field for each record.
     */
    std::string frames;
    for (const auto& [tag, size] : std::initializer_list<std::pair<const char*, int>>{
             {"icp4",   16},
             {"icp5",   32},
             {"icp6",   64},
             {"ic07",  128},
             {"ic08",  256},
             {"ic09",  512},
             {"ic10", 1024}
    }) {
        const auto frame = Frame(source, width, height, size);
        frames += tag;
        Append(frames, 8 + frame.size(), 4, true);
        frames += frame;
    }

    std::string header = "icns";
    Append(header, 8 + frames.size(), 4, true);
    return header + frames;
}

}

/**
 * @brief Decode a PNG once per build or retain a matching native container.
 * @param input Project icon file.
 * @param stage Per-build workspace.
 * @param target Windows, macOS or Linux section.
 * @return Source path for native formats or converted icon path.
 * @throws std::exception If the icon is unsupported, corrupt or unreadable.
 */
fs::path PrepareIcon(const fs::path& input, const fs::path& stage, std::string_view target) {
    /*
     * Limit source allocation independently of the decoder's dimension limit.
     */
    const auto size = fs::file_size(input);
    Require(size >= 8 && size <= 32 * 1024 * 1024, "Icon size must be between 8 bytes and 32 MiB");
    std::string   bytes(static_cast<size_t>(size), '\0');
    std::ifstream file(input, std::ios::binary);
    file.read(bytes.data(), bytes.size());
    Require(file.good(), "Cannot read icon: " + Utf8(input));
    if ((target == "windows" && bytes.starts_with(std::string_view("\0\0\1\0", 4))) ||
        (target == "macos" && bytes.starts_with("icns"))) {
        return input;
    }

    /*
     * Decode to four channels regardless of source palette or alpha format.
     */
    int                                                              width  = 0;
    int                                                              height = 0;
    const std::unique_ptr<unsigned char, decltype(&stbi_image_free)> pixels(
        stbi_load_from_memory(
            reinterpret_cast<const unsigned char*>(bytes.data()),
            static_cast<int>(bytes.size()),
            &width,
            &height,
            nullptr,
            4),
        stbi_image_free);
    Require(pixels != nullptr, "Expected a valid PNG or matching native icon: " + Utf8(input));
    if (target == "linux") {
        return input;
    }

    /*
     * Use a private file so native backends never rewrite the supplied PNG.
     */
    const bool windows = target == "windows";
    const auto output  = stage / (windows ? "app.ico" : "app.icns");
    WriteText(
        output,
        windows ? WindowsIcon(pixels.get(), width, height) : MacIcon(pixels.get(), width, height));
    return output;
}

}
