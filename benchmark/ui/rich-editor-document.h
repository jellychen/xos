/**
 * @file rich-editor-document.h
 * @brief Generates distinct mixed-language lines for the native rich editor workloads.
 */

#ifndef NXR_BENCHMARK_UI_RICH_EDITOR_DOCUMENT_H
#define NXR_BENCHMARK_UI_RICH_EDITOR_DOCUMENT_H

#include <cstddef>
#include <string>
#include <string_view>

namespace XOS::UI::Benchmark {

/**
 * @brief UTF-16 units per stress paragraph, including the terminating newline.
 */
inline constexpr std::size_t kRichStressUnitsPerRow = 24;

/**
 * @brief Independently styled spans per stress paragraph.
 */
inline constexpr std::size_t kRichStressSpansPerRow = 6;

/**
 * @brief Paragraph count for the hundred-thousand-unit document.
 */
inline constexpr std::size_t kRichStressHundredThousandRows = 4167;

/**
 * @brief Paragraph count for the million-unit document.
 */
inline constexpr std::size_t kRichStressMillionRows = 41667;

/**
 * @brief Build an editable Delta with distinct paragraphs, Han characters and an emoji.
 * @param rows Paragraph count, with six style spans per paragraph.
 * @return UTF-8 Delta document.
 */
[[nodiscard]] inline std::string BuildRichStressDocument(std::size_t rows) {
    constexpr std::string_view digits = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ";
    constexpr std::string_view suffix =
        R"(","attributes":{"bold":true}},{"insert":" あお ","attributes":{"italic":true}},{"insert":" 🙂 ","attributes":{"color":"#8246B3"}},{"insert":" 123","attributes":{"underline":true}},{"insert":" 风景 ","attributes":{"background":"#F0E2C1"}},{"insert":" 终点\n","attributes":{"strike":true}})";
    std::string document = R"({"ops":[)";
    document.reserve(document.size() + rows * (suffix.size() + 20) + 2);
    for (std::size_t row = 0; row < rows; ++row) {
        if (row != 0) {
            document += ',';
        }
        auto        value = row;
        std::string label(4, '0');
        for (auto digit = label.rbegin(); digit != label.rend(); ++digit) {
            *digit = digits[value % digits.size()];
            value /= digits.size();
        }
        document += R"({"insert":")";
        document += label;
        document += suffix;
    }
    document += "]}";
    return document;
}

}

#endif
