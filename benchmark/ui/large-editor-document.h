/**
 * @file large-editor-document.h
 * @brief Shares large text fixtures between editor tests and the native sample.
 */

#ifndef NXR_BENCHMARK_UI_LARGE_EDITOR_DOCUMENT_H
#define NXR_BENCHMARK_UI_LARGE_EDITOR_DOCUMENT_H

#include <cstddef>
#include <string>
#include <string_view>

namespace XOS::UI::Benchmark {

/**
 * @brief Number of Chinese characters before each numbered fixture label.
 */
inline constexpr int kLargeEditorLineLength = 50;

/**
 * @brief Number of numbered lines in the standard 500,000-character fixture.
 */
inline constexpr int kLargeEditorLines = 10000;

/**
 * @brief Number of numbered lines in the 5,000,000-character fixture.
 */
inline constexpr int kExtendedEditorLines = 100000;

/**
 * @brief UTF-16 field capacity for the extended fixture and user edits.
 */
inline constexpr std::string_view kExtendedEditorCapacity = "8388608";

/**
 * @brief Plain-text fixture and an interior position near the start of the long paragraph.
 */
struct LargeEditorDocument {
    /**
     * @brief UTF-8 text containing the requested number of lines plus fixture labels.
     */
    std::string text_;

    /**
     * @brief UTF-16 offset for jumping into the long paragraph in the mixed fixture.
     */
    std::size_t middle_offset_ = 0;
};

/**
 * @brief Generate a large mutable editor fixture with numbered text for navigation.
 * @param mode Empty for separate lines, or "mixed-paragraph" or "single-paragraph".
 * @param lines Number of numbered lines, each containing 50 Chinese characters.
 * @return Owned fixture text and its navigation target.
 */
[[nodiscard]] inline LargeEditorDocument BuildLargeEditorDocument(
    std::string_view mode,
    int              lines = kLargeEditorLines) {
    constexpr int       kOutsideLines = 200;
    LargeEditorDocument document;
    std::string         line;
    for (int index = 0; index < kLargeEditorLineLength; ++index) {
        line += "文";
    }
    document.text_.reserve(lines * (line.size() + 6));
    for (int index = 0; index < lines; ++index) {
        const auto number = std::to_string(index);
        const bool shortLine =
            mode.empty() || (mode == "mixed-paragraph" &&
                             (index < kOutsideLines || index >= lines - kOutsideLines - 1));
        document.text_ += line;
        document.text_ += number;
        if (shortLine) {
            document.text_ += '\n';
        }
        if (index <= kOutsideLines) {
            document.middle_offset_ += kLargeEditorLineLength + number.size() + shortLine;
        }
    }
    return document;
}

}

#endif
