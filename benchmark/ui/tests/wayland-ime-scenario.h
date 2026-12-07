/**
 * @file wayland-ime-scenario.h
 * @brief Text values shared by the Wayland input-method protocol server and client checks.
 */

#ifndef NXR_BENCHMARK_UI_TESTS_WAYLAND_IME_SCENARIO_H
#define NXR_BENCHMARK_UI_TESTS_WAYLAND_IME_SCENARIO_H

#include <string>
#include <string_view>

namespace XOS::UI::Test {

/**
 * @brief Unedited text with a supplementary scalar and a backward CJK selection.
 */
inline constexpr std::string_view kImeOriginal = "A你🙂选界Z";

/**
 * @brief Committed text after deleting on both sides of the selection and inserting one character.
 */
inline constexpr std::string_view kImeReplacement = "A你好Z";

/**
 * @brief Password used to verify that private surrounding text stays inside the editor.
 */
inline constexpr std::string_view kImePassword = "sensitive-测试";

/**
 * @brief Length of the document used to exercise the bounded UTF-8 context on both sides.
 */
inline constexpr std::size_t kImeDocumentScalars = 2000;

/**
 * @brief Generate supplementary characters whose UTF-8 length exceeds the protocol limit.
 * @param count Number of four-byte scalars to include.
 * @return UTF-8 test text with one grapheme per scalar.
 */
[[nodiscard]] inline std::string MakeImeDocument(std::size_t count) {
    std::string text;
    text.reserve(count * 4);
    for (std::size_t index = 0; index < count; ++index) {
        text += "🙂";
    }
    return text;
}

}

#endif
