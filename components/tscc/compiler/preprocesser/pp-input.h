/**
 * @file pp-input.h
 * @brief Defines the token and character interface for preprocessing input sources.
 */

#ifndef TSCC_PP_INPUT_H
#define TSCC_PP_INPUT_H

#include "pp-context.h"

namespace XOS::TSCC::PP {

/**
 * @brief Defines the token and character interface for preprocessing input sources.
 */
class TPPContext::TInput {
public:

    /**
     * @brief Allocates short-lived object storage from the active request pool.
     * @param size Complete derived-object size requested by a new expression.
     * @return Aligned pool-owned storage, reclaimed when the request scope ends.
     */
    static void* operator new(size_t size) {
        return GetThreadPoolAllocator().Allocate(size);
    }

    /**
     * @brief Accepts deletion after normal destructor execution without freeing pooled storage.
     * @param memory Previously allocated pool object; storage is reclaimed with the request.
     */
    static void operator delete(void* memory) noexcept {
        (void)memory;
    }

    /**
     * @brief Initializes an unfinished input bound to its preprocessing context.
     *
     * @param p Non-null borrowed preprocessing context that owns the surrounding input stack.
     */
    TInput(TPPContext* p) : done_(false), pp_(p) {
    }

    /**
     * @brief Destroys this TInput object; borrowed dependencies remain owned by their callers.
     */
    virtual ~TInput() {
    }

    /**
     * @brief Defines token scanning for an input; implementations fill token metadata when
     * applicable.
     *
     * @param token Non-null token storage read and updated with spelling, payload, spacing and
     * source location as scanning proceeds.
     * @return Next token code, newline at a directive boundary, or EndOfInput when the input is
     * exhausted.
     */
    virtual int Scan(TPpToken* token) = 0;

    /**
     * @brief Reads a source character through the active input implementation.
     *
     * @return Unsigned source character code, or EndOfInput when no character remains.
     */
    virtual int Getch() = 0;

    /**
     * @brief Pushes back one character through the active input implementation.
     */
    virtual void Ungetch() = 0;

    /**
     * @brief Checks whether the active input is positioned before token pasting.
     *
     * @return True if the next replacement token participates in a paste; false for inputs without
     * pasting.
     */
    virtual bool PeekPasting() {
        return false;
    }

    /**
     * @brief Checks whether the next token can continue a non-spaced pasted token.
     *
     * @param value Character or atom code used by this operation.
     * @return True if atom is an identifier followed without whitespace by a token that can
     * continue a paste.
     */
    virtual bool PeekContinuedPasting(int value) {
        return false;
    }

    /**
     * @brief Checks whether the current macro replacement list has been exhausted.
     *
     * @return True if the active macro body has no remaining replacement tokens; false for
     * non-macro inputs.
     */
    virtual bool EndOfReplacementList() {
        return false;
    }

    /**
     * @brief Checks whether the active input is a macro expansion source.
     *
     * @return True for a macro-replacement input; false for other input kinds.
     */
    virtual bool IsMacroInput() {
        return false;
    }

    /**
     * @brief Checks whether this input reads directly from shader source text.
     *
     * @return True for an input that scans physical shader characters; false for token replay
     * inputs.
     */
    virtual bool IsStringInput() {
        return false;
    }

    /**
     * @brief Initializes state when an input source becomes active.
     */
    virtual void NotifyActivated() {
    }

    /**
     * @brief Restores host state and releases resources when an input source is removed.
     */
    virtual void NotifyDeleted() {
    }

protected:

    /**
     * @brief Whether this finite replay input has already emitted its contents.
     */
    bool done_;

    /**
     * @brief Borrowed preprocessing context. Must outlive this input source.
     */
    TPPContext* pp_;
};

}  // namespace XOS::TSCC::PP

#endif
