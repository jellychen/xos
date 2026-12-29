/**
 * @file cpp-syntax.h
 * @brief Declares lightweight C++ source highlighting and cross-paragraph lexical context.
 */

#ifndef NXR_UI_VIEW_CONTROLLER_ADVANCED_CPP_SYNTAX_H
#define NXR_UI_VIEW_CONTROLLER_ADVANCED_CPP_SYNTAX_H

#include <cstddef>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace XOS::UI::Detail {

/**
 * @brief Color roles for lexical C++ source spans.
 */
enum class CppToken {
    /**
     * @brief Preprocessor directives and C++ keywords.
     */
    KEYWORD,

    /**
     * @brief Built-in type names.
     */
    TYPE,

    /**
     * @brief Identifiers immediately followed by a call or parameter list.
     */
    FUNCTION,

    /**
     * @brief Quoted literals and included header paths.
     */
    STRING,

    /**
     * @brief Numeric and built-in constant literals.
     */
    NUMBER,

    /**
     * @brief Line or block comments.
     */
    COMMENT,
};

/**
 * @brief A delimited token whose lexical state can continue into another laid-out block.
 */
struct CppContinuation {
    /**
     * @brief Inclusive source start in UTF-16 code units.
     */
    std::size_t first_;

    /**
     * @brief Exclusive source end in UTF-16 code units.
     */
    std::size_t last_;

    /**
     * @brief Closing delimiter, or a marker for an escaped line comment.
     */
    std::u16string delimiter_;
};

/**
 * @brief Index only multiline delimited tokens for a committed document revision.
 * @param text Borrowed UTF-16 source.
 * @param spans Reusable output storage, ordered by source offset.
 */
void IndexCppContinuations(std::u16string_view text, std::vector<CppContinuation>& spans);

/**
 * @brief Refresh a changed region and reuse lexical spans beyond an unchanged line boundary.
 * @param text Committed source after the change.
 * @param first Unchanged physical line start before the change.
 * @param oldEnd Following physical line start or document end before the change.
 * @param newEnd Position of the same boundary after the change.
 * @param spans Existing continuation index for the previous text.
 * @return True when the indexes are synchronized at both ends and were updated.
 */
[[nodiscard]] bool UpdateCppContinuations(
    std::u16string_view           text,
    std::size_t                   first,
    std::size_t                   oldEnd,
    std::size_t                   newEnd,
    std::vector<CppContinuation>& spans);

/**
 * @brief Emit styled spans in source order, leaving every intervening character unchanged.
 * @param text Text of one visible block.
 * @param context Closing delimiter inherited from the preceding source, or empty.
 * @param visit Callback borrowing the offsets and color role of each span.
 */
void VisitCppTokens(
    std::u16string_view                                            text,
    std::u16string_view                                            context,
    const std::function<void(std::size_t, std::size_t, CppToken)>& visit);

}

#endif
