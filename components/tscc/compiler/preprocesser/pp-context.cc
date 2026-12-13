/**
 * @file pp-context.cc
 * @brief Input-stack management and macro-definition storage.
 */

#include "pp-strings.h"

#include <cstdlib>
#include <climits>

#include "pp-internal.h"
#include "pp-compatibility-policy.h"

namespace XOS::TSCC::PP {

/**
 * @brief Initializes macro state, atom mappings and the input stack for one request.
 *
 * @param pc Borrowed host context that must outlive the preprocessing context.
 * @param rootFileName Borrowed logical root filename, valid throughout preprocessing.
 * @param inclr Borrowed include resolver that must outlive the preprocessing context.
 */
TPPContext::TPPContext(TParseContextBase& pc, const char* rootFileName, TShader::Includer& inclr)
    : preamble_(nullptr),
      strings_(nullptr),
      previous_token_('\n'),
      parse_context_(pc),
      includer_(inclr),
      in_comment_(false),
      root_file_name_(rootFileName),
      disable_escape_sequences_(false),
      in_else_skip_(false) {
    if_depth_ = 0;
    for (else_tracker_ = 0; else_tracker_ < max_if_nesting_; else_tracker_++) {
        else_seen_[else_tracker_] = false;
    }
    else_tracker_ = 0;
}

/**
 * @brief Removes every active input and releases context-owned preprocessing resources.
 */
TPPContext::~TPPContext() {
    delete[] preamble_;

    while (!input_stack_.empty()) {
        PopInput();
    }
}

/**
 * @brief Attaches a source scanner and resets version-directive tracking.
 *
 * @param input Borrowed source scanner that must remain valid while its input is active.
 * @param versionWillBeError Whether encountering a version directive must be diagnosed as
 * misplaced.
 * @param deferExtensionMacros Whether immutable extension macros can be defined on first use.
 */
void TPPContext::SetInput(
    TInputScanner& input,
    bool           versionWillBeError,
    bool           deferExtensionMacros) {
    assert(input_stack_.size() == 0);

    PushInput(new TStringInput(this, input));

    error_on_version_   = versionWillBeError;
    version_seen_       = false;
    predefined_version_ = deferExtensionMacros ? parse_context_.version_ : 0;
    predefined_essl_    = parse_context_.profile_ == E_ES_PROFILE;
}

/**
 * @brief Pushes an input source and invokes its activation hook.
 *
 * @param in Non-null heap input transferred to the context; deleted when popped.
 */
void TPPContext::PushInput(TInput* in) {
    input_stack_.push_back(in);
    in->NotifyActivated();
}

/**
 * @brief Invokes the active input removal hook, deletes it and restores the previous input.
 */
void TPPContext::PopInput() {
    input_stack_.back()->NotifyDeleted();
    delete input_stack_.back();
    input_stack_.pop_back();
}

/**
 * @brief Looks up a macro definition by its interned atom identifier.
 *
 * @param atom Interned token or spelling identifier in the current atom table.
 * @param spelling Source spelling when it is available before interning.
 * @return Borrowed definition pointer, or null if no definition is stored for the atom.
 */
TPPContext::MacroSymbol* TPPContext::LookupMacroDef(int atom, const char* spelling) {
    if (atom != 0) {
        const auto existing = macro_defs_.find(atom);
        if (existing != macro_defs_.end()) {
            return &existing->second;
        }
    }
    if (predefined_version_ == 0) {
        return nullptr;
    }
    if (spelling == nullptr && atom != 0) {
        spelling = atom_strings_.GetString(atom);
    }
    if (spelling == nullptr || spelling[0] != 'G' || spelling[1] != 'L' || spelling[2] != '_' ||
        !PpGlslangPredefinedMacro(spelling, predefined_version_, predefined_essl_)) {
        return nullptr;
    }

    /*
     * The recorded replacement matches scanning a synthetic `#define GL_... 1`.
     * Once materialized, an explicit #undef remains visible in the table.
     */
    if (atom == 0) {
        atom = atom_strings_.GetAddAtom(spelling);
    }
    auto&    macro = macro_defs_[atom];
    TPpToken token;
    token.name_[0] = '1';
    token.name_[1] = '\0';
    token.ival_    = 1;
    token.space_   = true;
    macro.body_.PutToken(PP_ATOM_CONST_INT, &token);
    return &macro;
}

/**
 * @brief Stores or replaces a macro definition for an interned atom identifier.
 *
 * @param atom Interned token or spelling identifier in the current atom table.
 * @param macroDef Macro definition copied into the context-owned symbol table.
 */
void TPPContext::AddMacroDef(int atom, MacroSymbol& macroDef) {
    macro_defs_[atom] = macroDef;
}

/**
 * @brief Reads a token from the input stack, popping exhausted inputs and tracking directive
 * placement.
 *
 * @param ppToken Token storage used while scanning. Pointer arguments must be non-null; the active
 * operation determines which token fields are updated.
 * @return Next token code, newline at a directive boundary, or EndOfInput when the input is
 * exhausted.
 */
int TPPContext::ScanToken(TPpToken* ppToken) {
    int token = EndOfInput;

    while (!input_stack_.empty()) {
        token = input_stack_.back()->Scan(ppToken);
        if (token != EndOfInput || input_stack_.empty()) {
            break;
        }
        PopInput();
    }
    if (!input_stack_.empty() && input_stack_.back()->IsStringInput() && !in_else_skip_) {
        if (token == '\n') {
            for (const auto& loc : repeated_hashes_) {
                parse_context_.PpError(
                    loc, Text::kCanBePrecededInItsLineOnlyBy, Text::kHash, Text::kEmpty);
            }
            repeated_hashes_.clear();
            pending_hash_ = false;
            seen_hash_    = false;
        } else if (pending_hash_ || token == '#') {
            /*
             * Pair consecutive hashes before classifying standalone markers. A final
             * unmatched hash is left to the directive parser at the newline.
             */
            if (pending_hash_ && token == '#') {
                pending_hash_ = false;
            } else if (pending_hash_) {
                if (seen_hash_) {
                    repeated_hashes_.push_back(pending_hash_loc_);
                }
                seen_hash_    = true;
                pending_hash_ = false;
            } else {
                pending_hash_loc_ = ppToken->loc_;
                pending_hash_     = true;
            }
        }
    }
    if (token != '\n' && token != EndOfInput && ppToken->loc_.line_ > INT_MAX) {
        parse_context_.PpError(
            ppToken->loc_,
            Text::kLogicalSourceLineExceedsImplementationRange,
            Text::kPreprocessor,
            Text::kEmpty);
        return EndOfInput;
    }
    if (token == PP_ATOM_IDENTIFIER) {
        MacroSymbol* macro = LookupMacroDef(atom_strings_.GetAtom(ppToken->name_), ppToken->name_);
        if (macro && macro->busy_) {
            ppToken->fully_expanded_ = true;
        }
    }
    return token;
}

/**
 * @brief Reads a character from the active preprocessing input.
 *
 * @return Unsigned source character code, or EndOfInput when no character remains.
 */
int TPPContext::GetChar() {
    return input_stack_.back()->Getch();
}

/**
 * @brief Pushes the last character back into the active preprocessing input.
 */
void TPPContext::UngetChar() {
    input_stack_.back()->Ungetch();
}

/**
 * @brief Checks whether the active input is positioned before token pasting.
 *
 * @return True if the next replacement token participates in a paste; false for inputs without
 * pasting.
 */
bool TPPContext::PeekPasting() {
    return !input_stack_.empty() && input_stack_.back()->PeekPasting();
}

/**
 * @brief Checks whether the next token can continue a non-spaced pasted token.
 *
 * @param a Atom or character code to compare with the next recorded token.
 * @return True if atom is an identifier followed without whitespace by a token that can continue a
 * paste.
 */
bool TPPContext::PeekContinuedPasting(int a) {
    return !input_stack_.empty() && input_stack_.back()->PeekContinuedPasting(a);
}

/**
 * @brief Checks whether the current macro replacement list has been exhausted.
 *
 * @return True if the active macro body has no remaining replacement tokens; false for non-macro
 * inputs.
 */
bool TPPContext::EndOfReplacementList() {
    return input_stack_.empty() || input_stack_.back()->EndOfReplacementList();
}

/**
 * @brief Checks whether the active input is a macro expansion source.
 *
 * @return True for a macro-replacement input; false for other input kinds.
 */
bool TPPContext::IsMacroInput() {
    return input_stack_.size() > 0 && input_stack_.back()->IsMacroInput();
}

}  // namespace XOS::TSCC::PP
