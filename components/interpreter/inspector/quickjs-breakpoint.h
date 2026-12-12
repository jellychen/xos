/**
 * @file quickjs-breakpoint.h
 * @brief A URL breakpoint can apply to future scripts with the same name.
 */

#ifndef COMPONENTS_INTERPRETER_INSPECTOR_QUICKJS_BREAKPOINT_H
#define COMPONENTS_INTERPRETER_INSPECTOR_QUICKJS_BREAKPOINT_H

#include "quickjs-position.h"

#include <cstdint>
#include <map>
#include <string>

namespace XOS::Interpreter::Inspector {

/**
 * @brief A URL breakpoint can apply to future scripts with the same name.
 */
struct QuickJsBreakpoint {
    /**
     * @brief Stable identifier returned to the client.
     */
    std::string id_;

    /**
     * @brief URL for future scripts, or the exact script ID for a single script.
     */
    std::string   url_;
    std::uint32_t script_;

    /**
     * @brief Requested location before advancing to an executable statement.
     */
    QuickJsPosition requested_;

    /**
     * @brief Optional JavaScript condition evaluated in the suspended frame.
     */
    std::string condition_;

    /**
     * @brief Resolved statement indexed by each matching script ID.
     */
    std::map<std::uint32_t, QuickJsPosition> resolved_;
};

}  // namespace XOS::Interpreter::Inspector

#endif  // COMPONENTS_INTERPRETER_INSPECTOR_QUICKJS_BREAKPOINT_H
