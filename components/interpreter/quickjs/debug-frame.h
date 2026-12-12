/**
 * @file debug-frame.h
 * @brief Shares a suspended QuickJS frame with the optional debugger.
 */

#ifndef COMPONENTS_INTERPRETER_QUICKJS_DEBUG_FRAME_H
#define COMPONENTS_INTERPRETER_QUICKJS_DEBUG_FRAME_H

#include <quickjs.h>

/**
 * @brief One suspended JavaScript frame. Values and atoms are borrowed until execution resumes.
 */
typedef struct PetDebugFrame {
    /**
     * @brief Script ID and zero-based line and column of the next statement.
     */
    uint32_t script_;
    int      line_;
    int      column_;

    /**
     * @brief Borrowed function name atom, or zero for anonymous code.
     */
    JSAtom name_;

    /**
     * @brief Borrowed receiver for the suspended invocation.
     */
    JSValue receiver_;
} PetDebugFrame;

#endif  // COMPONENTS_INTERPRETER_QUICKJS_DEBUG_FRAME_H
