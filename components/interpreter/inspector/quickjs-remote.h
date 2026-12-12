/**
 * @file quickjs-remote.h
 * @brief A remote handle belongs to a client, an optional group and possibly one pause.
 */

#ifndef COMPONENTS_INTERPRETER_INSPECTOR_QUICKJS_REMOTE_H
#define COMPONENTS_INTERPRETER_INSPECTOR_QUICKJS_REMOTE_H

#include "../quickjs/value.h"

#include <string>

namespace XOS::Interpreter::Inspector {

/**
 * @brief A remote handle belongs to a client, an optional group and possibly one pause.
 */
struct QuickJsRemote {
    /**
     * @brief Strong reference owned by the debugger until release or disconnect.
     */
    Detail::JsValue value_;

    /**
     * @brief Client-selected group for bulk release.
     */
    std::string group_;

    /**
     * @brief Whether this object must expire on resume.
     */
    bool paused_;
};

}  // namespace XOS::Interpreter::Inspector

#endif  // COMPONENTS_INTERPRETER_INSPECTOR_QUICKJS_REMOTE_H
