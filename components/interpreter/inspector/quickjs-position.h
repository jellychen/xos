/**
 * @file quickjs-position.h
 * @brief Zero-based DevTools position.
 */

#ifndef COMPONENTS_INTERPRETER_INSPECTOR_QUICKJS_POSITION_H
#define COMPONENTS_INTERPRETER_INSPECTOR_QUICKJS_POSITION_H

#include <compare>

namespace XOS::Interpreter::Inspector {

/**
 * @brief Zero-based DevTools position.
 */
struct QuickJsPosition {
    /**
     * @brief Zero-based source line and UTF-16 column.
     */
    int line_;
    int column_;

    /**
     * @brief Order statements first by line and then by column.
     * @param other Position in the same source.
     * @return Lexicographic order for breakpoint resolution.
     */
    auto operator<=>(const QuickJsPosition& other) const = default;
};

}  // namespace XOS::Interpreter::Inspector

#endif  // COMPONENTS_INTERPRETER_INSPECTOR_QUICKJS_POSITION_H
