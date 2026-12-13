/**
 * @file pp-token-stream.cc
 * @brief Replay positioning and paste lookahead for recorded token streams.
 */

#include "pp-internal.h"

namespace XOS::TSCC::PP {

/**
 * @brief Creates an empty recorded token stream positioned at its beginning.
 * @param preserveLocations Whether replay retains argument-origin locations instead of using the
 * invocation location.
 */
TPPContext::TokenStream::TokenStream(bool preserveLocations)
    : current_pos_(0), preserve_locations_(preserveLocations) {
}

/**
 * @brief Releases recorded token objects and their container state.
 */
TPPContext::TokenStream::~TokenStream() = default;

/**
 * @brief Checks the next recorded token without advancing the stream.
 *
 * @param atom Interned token or spelling identifier in the current atom table.
 * @return True if a token remains and its atom matches the requested atom.
 */
bool TPPContext::TokenStream::PeekToken(int atom) {
    return !AtEnd() && stream_[current_pos_].IsAtom(atom);
}

/**
 * @brief Checks whether all recorded tokens have been consumed.
 *
 * @return True if the replay cursor is at or beyond the recorded token count.
 */
bool TPPContext::TokenStream::AtEnd() {
    return current_pos_ >= stream_.size();
}

/**
 * @brief Rewinds the recorded token stream to its first token.
 */
void TPPContext::TokenStream::Reset() {
    current_pos_ = 0;
}

/**
 * @brief Checks whether the next token can continue a non-spaced pasted token.
 *
 * @param atom Interned token or spelling identifier in the current atom table.
 * @return True if atom is an identifier followed without whitespace by a token that can continue a
 * paste.
 */
bool TPPContext::TokenStream::PeekContinuedPasting(int atom) {
    if (!AtEnd() && atom == PP_ATOM_IDENTIFIER && stream_[current_pos_].NonSpaced()) {
        switch (stream_[current_pos_].GetAtom()) {
        case PP_ATOM_CONST_INT:
        case PP_ATOM_CONST_UINT:
        case PP_ATOM_CONST_INT64:
        case PP_ATOM_CONST_UINT64:
        case PP_ATOM_CONST_INT16:
        case PP_ATOM_CONST_UINT16:
        case PP_ATOM_CONST_FLOAT:
        case PP_ATOM_CONST_DOUBLE:
        case PP_ATOM_CONST_FLOAT16:
        case PP_ATOM_CONST_STRING:
        case PP_ATOM_IDENTIFIER:    return true;
        default:                    break;
        }
    }

    return false;
}
}  // namespace XOS::TSCC::PP
