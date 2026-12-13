/**
 * @file pp-token-stream.h
 * @brief Records and replays preprocessing tokens for macro definitions and arguments.
 */

#ifndef TSCC_PP_TOKEN_STREAM_H
#define TSCC_PP_TOKEN_STREAM_H

#include "pp-context.h"

namespace XOS::TSCC::PP {

/**
 * @brief Records and replays preprocessing tokens for macro definitions and arguments.
 */
class TPPContext::TokenStream {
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

    class Token;

    /**
     * @brief Creates an empty recorded token stream positioned at its beginning.
     * @param preserveLocations Whether replay retains argument-origin locations instead of using
     * the invocation location.
     */
    explicit TokenStream(bool preserveLocations = false);

    /**
     * @brief Releases recorded token objects and their container state.
     */
    ~TokenStream();

    /**
     * @brief Appends a token and its spelling to a recorded replacement stream.
     *
     * @param atom Token code stored alongside the recorded token spelling and payload.
     * @param ppToken Token storage used while scanning. Pointer arguments must be non-null; the
     * active operation determines which token fields are updated.
     */
    void PutToken(int atom, TPpToken* ppToken);

    /**
     * @brief Checks the next recorded token without advancing the stream.
     *
     * @param atom Interned token or spelling identifier in the current atom table.
     * @return True if a token remains and its atom matches the requested atom.
     */
    bool PeekToken(int atom);

    /**
     * @brief Checks whether the next token can continue a non-spaced pasted token.
     *
     * @param atom Interned token or spelling identifier in the current atom table.
     * @return True if atom is an identifier followed without whitespace by a token that can
     * continue a paste.
     */
    bool PeekContinuedPasting(int atom);

    /**
     * @brief Reads a recorded token and applies preprocessing context checks.
     *
     * @param parseContext Borrowed host context providing diagnostics and language settings.
     * @param ppToken Token storage used while scanning. Pointer arguments must be non-null; the
     * active operation determines which token fields are updated.
     * @return Next token code, newline at a directive boundary, or EndOfInput when the input is
     * exhausted.
     */
    int GetToken(TParseContextBase& parseContext, TPpToken* ppToken);

    /**
     * @brief Checks whether all recorded tokens have been consumed.
     *
     * @return True if the replay cursor is at or beyond the recorded token count.
     */
    bool AtEnd();

    /**
     * @brief Checks for a following paste operator or an inherited end-of-stream paste.
     *
     * @param lastTokenPastes Whether the final stream token inherits a paste from its enclosing
     * stream.
     * @return True if a paste operator follows, including a paste inherited at the end of this
     * stream.
     */
    bool PeekTokenizedPasting(bool lastTokenPastes);

    /**
     * @brief Checks whether the next non-space tokens form an unprocessed paste operator.
     *
     * @return True if the next non-space recorded tokens form an unprocessed paste operator.
     */
    bool PeekUntokenizedPasting();

    /**
     * @brief Rewinds the recorded token stream to its first token.
     */
    void Reset();

protected:

    /**
     * @brief Owned recorded tokens in their original replacement-list order.
     */
    TVector<Token> stream_;

    /**
     * @brief Index of the next recorded token. Recommended range: [0, stream_.size()].
     */
    size_t current_pos_;

    /**
     * @brief Whether argument-origin source locations survive replay.
     */
    bool preserve_locations_;
};

}  // namespace XOS::TSCC::PP

#endif
