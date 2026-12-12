/**
 * @file quickjs-script.h
 * @brief Retained source and sorted, deduplicated bytecode locations.
 */

#ifndef COMPONENTS_INTERPRETER_INSPECTOR_QUICKJS_SCRIPT_H
#define COMPONENTS_INTERPRETER_INSPECTOR_QUICKJS_SCRIPT_H

#include "quickjs-position.h"

#include <cstdint>
#include <string>
#include <vector>

namespace XOS::Interpreter::Inspector {

/**
 * @brief Retained source and sorted, deduplicated bytecode locations.
 */
struct QuickJsScript {
    /**
     * @brief Session-local script identifier used by DevTools.
     */
    std::uint32_t id_;

    /**
     * @brief Owned script name and UTF-8 source for the Sources panel.
     */
    std::string url_;
    std::string source_;

    /**
     * @brief Executable statement locations in source order.
     */
    std::vector<QuickJsPosition> locations_;
};

}  // namespace XOS::Interpreter::Inspector

#endif  // COMPONENTS_INTERPRETER_INSPECTOR_QUICKJS_SCRIPT_H
