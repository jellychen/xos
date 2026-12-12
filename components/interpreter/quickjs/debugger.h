/**
 * @file debugger.h
 * @brief Private statement and suspended-frame interface for the bundled QuickJS build.
 */

#ifndef COMPONENTS_INTERPRETER_QUICKJS_DEBUGGER_H
#define COMPONENTS_INTERPRETER_QUICKJS_DEBUGGER_H

#include "debug-frame.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Borrowed by one context until its inspector detaches. All callbacks run on its owner
 * thread.
 */
typedef struct PetDebugHooks {
    /**
     * @brief Borrowed inspector session, valid until explicit detach.
     */
    void* owner_;

    /**
     * @brief Guard against recursively debugging a protocol command.
     */
    bool busy_;

    /**
     * @brief Service pending work before entering the target context.
     */
    void (*before_execution_)(void*);

    /**
     * @brief Report the script ID, name, source range and borrowed compiled body.
     */
    void (*parsed_)(void*, uint32_t, const char*, const char*, size_t, JSValueConst);

    /**
     * @brief Report a statement location and whether it requests an explicit pause.
     */
    void (*statement_)(void*, uint32_t, int, int, bool);
} PetDebugHooks;

/**
 * @brief Record an executable location while visiting a compiled function.
 * @param owner Borrowed destination supplied to PetVisitLocations.
 * @param line Zero-based source line.
 * @param column Zero-based source column.
 */
typedef void PetDebugLocation(void* owner, int line, int column);

/**
 * @brief Attach to one context per heap. Passing NULL detaches it.
 * @param ctx Target context.
 * @param hooks Callback table borrowed until detach, or null to detach.
 * @return False if the heap is busy or already has an inspector.
 */
bool PetSetDebugger(JSContext* ctx, PetDebugHooks* hooks);

/**
 * @brief Service startup and queued commands on entry from the host.
 * @param ctx Context about to run code.
 * @return True if the debugger is attached and script caching should be skipped.
 */
bool PetBeforeExecution(JSContext* ctx);

/**
 * @brief Enumerate executable locations in the compiled script and its nested functions.
 * @param function Borrowed compiled function.
 * @param visit Visitor called once per trace location.
 * @param owner Payload passed through to the visitor.
 */
void PetVisitLocations(JSValueConst function, PetDebugLocation* visit, void* owner);

/**
 * @brief Count instrumented stack frames in the debuggee.
 * @param ctx Paused debuggee.
 * @return Number of visible JavaScript frames.
 */
int PetFrameCount(JSContext* ctx);

/**
 * @brief Read frame metadata by depth, starting at zero for the most recent frame.
 * @param ctx Paused debuggee.
 * @param index Zero-based frame depth.
 * @param result Receives borrowed frame metadata on success.
 * @return False for a missing frame.
 */
bool PetGetFrame(JSContext* ctx, int index, PetDebugFrame* result);

/**
 * @brief Copy visible variables into a new prototype-less scope object.
 * @param ctx Paused debuggee.
 * @param index Zero-based frame depth.
 * @return Owned scope snapshot or exception sentinel.
 */
JSValue PetFrameLocals(JSContext* ctx, int index);

/**
 * @brief Evaluate an expression in a suspended lexical scope, returning an owned result.
 * @param ctx Paused debuggee.
 * @param index Zero-based frame depth.
 * @param input Terminated expression borrowed during evaluation.
 * @param length Source length in bytes excluding the terminator.
 * @return Owned evaluation result or exception sentinel.
 */
JSValue PetFrameEval(JSContext* ctx, int index, const char* input, size_t length);

#ifdef __cplusplus
}
#endif

#endif  // COMPONENTS_INTERPRETER_QUICKJS_DEBUGGER_H
