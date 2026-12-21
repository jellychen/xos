/**
 * @file color-lut-text.cc
 * @brief Parse color lookup text formats and normalize their lattice ordering.
 */

#include "color-lut.h"
#include "common/strings/split.h"

#include <algorithm>
#include <cmath>
#include <locale>
#include <sstream>
#include <stdexcept>

namespace XOS::Nerion {
namespace {

/**
 * @brief Consume a nonempty line, preserving quotes in the optional title.
 * @param text Remaining input, advanced past the returned line.
 * @return Trimmed data or header, or an empty view when the input is consumed.
 */
std::string_view NextLine(std::string_view& text) {
    while (!text.empty()) {
        const auto newline = text.find('\n');
        auto       line    = XOS::Common::Strip(text.substr(0, newline));
        text.remove_prefix(newline == std::string_view::npos ? text.size() : newline + 1);
        if (!line.starts_with("TITLE")) {
            line = XOS::Common::Strip(line.substr(0, line.find('#')));
        }
        if (!line.empty()) {
            return line;
        }
    }
    return {};
}

/**
 * @brief Split the first token from a line without changing the RGB payload.
 * @param line Header or sample row from the text.
 * @return First token and its trimmed remainder.
 */
std::pair<std::string_view, std::string_view> Head(std::string_view line) {
    const auto separator = line.find_first_of(" \t\r\f\v");
    if (separator == std::string_view::npos) {
        return {line, {}};
    }
    return {line.substr(0, separator), XOS::Common::Strip(line.substr(separator))};
}

/**
 * @brief Replace the current numeric line of a locale-independent stream.
 * @param input Reusable parser with the classic locale.
 * @param line Complete numeric payload to parse.
 */
void ResetLine(std::istringstream& input, std::string_view line) {
    input.clear();
    input.str(std::string(line));
}

/**
 * @brief Read three finite decimal values with no extra columns.
 * @param input Numeric parser reused across rows.
 * @param line Remaining numeric row.
 * @return Parsed RGB triplet.
 */
Vec3 ReadRgb(std::istringstream& input, std::string_view line) {
    ResetLine(input, line);
    Vec3 rgb;
    if (!(input >> rgb.x_ >> rgb.y_ >> rgb.z_) || !(input >> std::ws).eof() ||
        !std::isfinite(rgb.x_) || !std::isfinite(rgb.y_) || !std::isfinite(rgb.z_)) {
        throw std::invalid_argument("Invalid RGB row in color LUT");
    }
    return rgb;
}

/**
 * @brief Strip a UTF-8 byte order marker without affecting text in later rows.
 * @param text Full input that may begin with the marker.
 * @return Text beginning at the first printable byte or whitespace.
 */
std::string_view WithoutBom(std::string_view text) {
    return text.starts_with("\xef\xbb\xbf") ? text.substr(3) : text;
}

}  // namespace

/**
 * @brief Parse a standalone cube, including Adobe RGB domains and Resolve input ranges.
 * @param text Source table with red varying fastest.
 * @return Shared GPU-ready color volume.
 */
std::shared_ptr<const ColorLut> ColorLut::ParseCube(std::string_view text) {
    text = WithoutBom(text);
    std::istringstream input;
    input.imbue(std::locale::classic());
    std::vector<Vec3> samples;
    unsigned          size = 0;
    Vec3              minimum{};
    Vec3              maximum{1, 1, 1};
    bool              hasMinimum = false;
    bool              hasMaximum = false;
    while (!text.empty()) {
        const auto line = NextLine(text);
        if (line.empty()) {
            break;
        }
        const auto [tag, payload] = Head(line);
        if (tag == "TITLE") {
            continue;
        }
        if (tag == "LUT_3D_SIZE") {
            ResetLine(input, payload);
            if (size != 0 || !(input >> size) || !(input >> std::ws).eof() || size < 2 ||
                size > 256) {
                throw std::invalid_argument("Invalid or duplicate LUT_3D_SIZE");
            }
        } else if (tag == "DOMAIN_MIN" || tag == "DOMAIN_MAX") {
            const bool lower   = tag == "DOMAIN_MIN";
            auto&      defined = lower ? hasMinimum : hasMaximum;
            if (defined || !samples.empty()) {
                throw std::invalid_argument("Duplicate or misplaced color LUT domain");
            }
            (lower ? minimum : maximum) = ReadRgb(input, payload);
            defined                     = true;
        } else if (tag == "LUT_3D_INPUT_RANGE") {
            float low{}, high{};
            ResetLine(input, payload);
            if (hasMinimum || hasMaximum || !samples.empty() || !(input >> low >> high) ||
                !(input >> std::ws).eof()) {
                throw std::invalid_argument("Invalid or duplicate LUT_3D_INPUT_RANGE");
            }
            minimum    = {low, low, low};
            maximum    = {high, high, high};
            hasMinimum = hasMaximum = true;
        } else {
            if (tag.starts_with("LUT_1D")) {
                throw std::invalid_argument(
                    "A .cube color LUT must contain one standalone 3D table");
            }
            if (size == 0 || samples.size() == std::size_t{size} * size * size) {
                throw std::invalid_argument("Unexpected sample row in .cube color LUT");
            }
            samples.push_back(ReadRgb(input, line));
        }
    }
    return FromSamples(size, samples, minimum, maximum);
}

/**
 * @brief Parse a uniform 3DL grid and transpose its blue-first output into red-first voxels.
 * @param text Grid and code-value rows from a .3dl file.
 * @return Byte-normalized volume using the r187 3DL loader's code-value scale.
 */
std::shared_ptr<const ColorLut> ColorLut::Parse3dl(std::string_view text) {
    text = WithoutBom(text);
    std::istringstream input;
    input.imbue(std::locale::classic());
    auto gridLine = NextLine(text);
    // The common 3DMESH envelope optionally sets bit depth. The table values define the scale.
    while (gridLine == "3DMESH" || Head(gridLine).first == "Mesh") {
        gridLine = NextLine(text);
    }
    ResetLine(input, gridLine);
    std::vector<std::int64_t> grid;
    while (!(input >> std::ws).eof()) {
        std::int64_t point{};
        if (!(input >> point) || point < 0 || point > 0xffffffff || grid.size() == 256) {
            throw std::invalid_argument("Invalid 3DL grid coordinate or size");
        }
        grid.push_back(point);
    }
    if (!input.eof() || grid.size() < 2 || grid[1] <= grid[0]) {
        throw std::invalid_argument("Missing or invalid 3DL grid");
    }
    // Adjacent intervals must agree so ordinary trilinear sampling can index this volume.
    const auto step = grid[1] - grid[0];
    for (std::size_t i = 2; i < grid.size(); ++i) {
        if (grid[i] - grid[i - 1] != step) {
            throw std::invalid_argument("Color LUT requires a uniformly spaced 3DL grid");
        }
    }
    const auto        axis  = grid.size();
    const auto        layer = axis * axis;
    const auto        count = layer * axis;
    std::vector<Vec3> samples;
    float             peak = 1;
    for (auto line = NextLine(text); !line.empty(); line = NextLine(text)) {
        const auto rgb = ReadRgb(input, line);
        if (samples.size() == count || std::min({rgb.x_, rgb.y_, rgb.z_}) < 0) {
            throw std::invalid_argument("Unexpected sample in .3dl color LUT");
        }
        samples.push_back(rgb);
        peak = std::max({peak, rgb.x_, rgb.y_, rgb.z_});
    }
    if (samples.size() != count) {
        throw std::invalid_argument("Incomplete .3dl color LUT");
    }
    const double scale = 255.0 / std::exp2(std::ceil(std::log2(static_cast<double>(peak))));
    std::vector<std::uint8_t> texels(count * 4, 255);
    for (std::size_t index = 0; index < count; ++index) {
        const auto  blue  = index % axis;
        const auto  green = (index / axis) % axis;
        const auto  red   = index / layer;
        const auto  voxel = (blue * layer + green * axis + red) * 4;
        const auto& rgb   = samples[index];
        texels[voxel]     = static_cast<std::uint8_t>(rgb.x_ * scale);
        texels[voxel + 1] = static_cast<std::uint8_t>(rgb.y_ * scale);
        texels[voxel + 2] = static_cast<std::uint8_t>(rgb.z_ * scale);
    }
    return std::shared_ptr<const ColorLut>(
        new ColorLut(static_cast<unsigned>(axis), {}, {1, 1, 1}, std::move(texels)));
}

}  // namespace XOS::Nerion
