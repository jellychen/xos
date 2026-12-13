/**
 * @file pp-context.h
 * @brief Owns macro definitions and the input stack for one GLSL preprocessing request.
 */

#ifndef TSCC_PP_CONTEXT_H
#define TSCC_PP_CONTEXT_H

#include "pp-strings.h"

#include <stack>
#include <unordered_map>

#include "pp-parse-context.h"
#include "pp-string-atom-map.h"
#include "pp-token.h"
#include "pp-integer.h"
#include "pp-tokens.h"

namespace XOS::TSCC::PP {

/**
 * @brief Outcome of one attempted macro expansion.
 */
enum MacroExpandResult {
    /**
     * @brief No macro expansion was started for the identifier.
     */
    MACRO_EXPAND_NOT_STARTED,

    /**
     * @brief Expansion failed after recording a preprocessing diagnostic.
     */
    MACRO_EXPAND_ERROR,

    /**
     * @brief A macro replacement input was pushed for subsequent token scanning.
     */
    MACRO_EXPAND_STARTED,

    /**
     * @brief An undefined identifier was replaced by integer zero.
     */
    MACRO_EXPAND_UNDEF
};

/**
 * @brief Owns macro definitions and the input stack for one GLSL preprocessing request.
 */
class TPPContext {
public:

    /**
     * @brief Initializes macro state, atom mappings and the input stack for one request.
     *
     * @param pc Borrowed host context that must outlive the preprocessing context.
     * @param rootFileName Borrowed logical root filename, valid for this request.
     * @param inclr Borrowed include resolver that must outlive the preprocessing context.
     */
    TPPContext(TParseContextBase& pc, const char* rootFileName, TShader::Includer& inclr);

    /**
     * @brief Removes every active input and releases context-owned preprocessing resources.
     */
    virtual ~TPPContext();

    /**
     * @brief Declares the optional preamble-setting hook retained from the upstream interface.
     *
     * Retained upstream declaration; the standalone entry point injects its preamble through the
     * scanner instead of calling this hook.
     *
     * @param preamble Borrowed preamble bytes of the separately specified length.
     * @param length Number of bytes in the supplied preamble, excluding any terminating NUL.
     */
    void SetPreamble(const char* preamble, size_t length);

    /**
     * @brief Expands macros and dispatches directives until the next output token is available.
     *
     * @param ppToken Token storage used while scanning. Pointer arguments must be non-null; the
     * active operation determines which token fields are updated.
     * @return Next token code, newline at a directive boundary, or EndOfInput when the input is
     * exhausted.
     */
    int Tokenize(TPpToken& ppToken);

    /**
     * @brief Combines adjacent replacement tokens around a paste operator and rescans the result.
     *
     * @param token Current token code; punctuation uses its character code and other tokens use
     * PP_ATOM values.
     * @param ppToken Token storage used while scanning. Pointer arguments must be non-null; the
     * active operation determines which token fields are updated.
     * @return Next token code, newline at a directive boundary, or EndOfInput when the input is
     * exhausted.
     */
    int TokenPaste(int token, TPpToken& ppToken);

    /**
     * @brief Reproduces the reference's identifier and operator paste replay rules when selected.
     * @param token Left preprocessing token.
     * @param ppToken Left token spelling and location, updated with the combined spelling.
     * @return Pasted kind, or the surviving left kind after a diagnosed paste error.
     */
    int TokenPasteCompatible(int token, TPpToken& ppToken);

    /**
     * @brief Rescans a pasted spelling and rejects text that does not form exactly one token.
     *
     * @param spelling Non-null NUL-terminated concatenated token spelling, borrowed during this
     * call.
     * @param ppToken Output token whose source location and leading spacing are preserved.
     * @return Relexed token kind, or PP_ATOM_BAD_TOKEN after recording an invalid-paste error.
     */
    int ScanPastedToken(const char* spelling, TPpToken& ppToken);

    class TInput;

    /**
     * @brief Attaches a source scanner and resets version-directive tracking.
     *
     * @param input Borrowed source scanner that must remain valid while its input is active.
     * @param versionWillBeError Whether encountering a version directive must be diagnosed as
     * misplaced.
     * @param deferExtensionMacros Whether to materialize the immutable extension macros only when
     * used.
     */
    void SetInput(TInputScanner& input, bool versionWillBeError, bool deferExtensionMacros = false);

    /**
     * @brief Pushes an input source and invokes its activation hook.
     *
     * @param in Non-null heap input transferred to the context; deleted when popped.
     */
    void PushInput(TInput* in);

    /**
     * @brief Invokes the active input removal hook, deletes it and restores the previous input.
     */
    void PopInput();

    class TokenStream;

    struct MacroSymbol;

    /**
     * @brief Pool-backed mapping from macro-name atom identifiers to macro definitions.
     */
    typedef TMap<int, MacroSymbol> TSymbolMap;

    /**
     * @brief Macro definitions indexed by interned macro-name atoms.
     */
    TSymbolMap macro_defs_;

    /**
     * @brief Looks up a macro definition by its interned atom identifier.
     *
     * @param atom Interned token or spelling identifier in the current atom table.
     * @param spelling Token spelling when it might not have been interned yet.
     * @return Borrowed definition pointer, or null if no definition is stored for the atom.
     */
    MacroSymbol* LookupMacroDef(int atom, const char* spelling = nullptr);

    /**
     * @brief Initial language version of deferred macros, or zero for text-defined preambles.
     */
    int predefined_version_ = 0;

    /**
     * @brief Initial profile used when considering which deferred macros exist.
     */
    bool predefined_essl_ = false;

    /**
     * @brief Stores or replaces a macro definition for an interned atom identifier.
     *
     * @param atom Interned token or spelling identifier in the current atom table.
     * @param macroDef Macro definition copied into the context-owned symbol table.
     */
    void AddMacroDef(int atom, MacroSymbol& macroDef);

protected:

    /**
     * @brief Disables copying of this object by retaining an inaccessible copy declaration.
     *
     * @param other Existing object referenced by the copy or assignment operation.
     */
    TPPContext(TPPContext& other);

    /**
     * @brief Disables assignment through an inaccessible declaration with no implementation.
     *
     * @param other Existing object referenced by the copy or assignment operation.
     * @return Reference to the assigned object; this inaccessible declaration has no definition.
     */
    TPPContext& operator=(TPPContext& other);

    /**
     * @brief Bidirectional mapping between preprocessing spellings and atom identifiers.
     */
    TStringAtomMap atom_strings_;

    /**
     * @brief Owned optional upstream preamble buffer; null when no preamble buffer is attached.
     */
    char* preamble_;

    /**
     * @brief Length metadata for the optional upstream preamble buffer.
     */
    int preamble_length_;

    /**
     * @brief Source-string pointer array used by this input or upstream context.
     */
    char** strings_;

    /**
     * @brief Byte lengths corresponding to the source-string pointers.
     */
    size_t* lengths_;

    /**
     * @brief Number of upstream source strings tracked by this context.
     */
    int num_strings_;

    /**
     * @brief Current upstream source-string index.
     */
    int current_string_;

    /**
     * @brief Most recently consumed token kind, used to recognize directive boundaries.
     */
    int previous_token_;

    /**
     * @brief Borrowed host context. Must outlive the preprocessing context.
     */
    TParseContextBase& parse_context_;

    /**
     * @brief Stores additional standalone hashes until that physical line is diagnosed.
     */
    TVector<TSourceLoc> repeated_hashes_;

    /**
     * @brief Location of a hash whose following token has yet to determine whether it is paired.
     */
    TSourceLoc pending_hash_loc_;

    /**
     * @brief Whether a physical token must be examined to complete a pending hash or pair.
     */
    bool pending_hash_ = false;

    /**
     * @brief Whether the current line already has one confirmed standalone hash.
     */
    bool seen_hash_ = false;

    /**
     * @brief Reads a token from the input stack, popping exhausted inputs and tracking directive
     * placement.
     *
     * @param ppToken Token storage used while scanning. Pointer arguments must be non-null; the
     * active operation determines which token fields are updated.
     * @return Next token code, newline at a directive boundary, or EndOfInput when the input is
     * exhausted.
     */
    int ScanToken(TPpToken* ppToken);

    /**
     * @brief Reads a character from the active preprocessing input.
     *
     * @return Unsigned source character code, or EndOfInput when no character remains.
     */
    int GetChar();

    /**
     * @brief Pushes the last character back into the active preprocessing input.
     */
    void UngetChar();

    /**
     * @brief Checks whether the active input is positioned before token pasting.
     *
     * @return True if the next replacement token participates in a paste; false for inputs without
     * pasting.
     */
    bool PeekPasting();

    /**
     * @brief Checks whether the next token can continue a non-spaced pasted token.
     *
     * @param a Atom or character code to compare with the next recorded token.
     * @return True if atom is an identifier followed without whitespace by a token that can
     * continue a paste.
     */
    bool PeekContinuedPasting(int a);

    /**
     * @brief Checks whether the current macro replacement list has been exhausted.
     *
     * @return True if the active macro body has no remaining replacement tokens; false for
     * non-macro inputs.
     */
    bool EndOfReplacementList();

    /**
     * @brief Checks whether the active input is a macro expansion source.
     *
     * @return True for a macro-replacement input; false for other input kinds.
     */
    bool IsMacroInput();

    /**
     * @brief Maximum number of conditional nesting states that can be stored.
     */
    static const int max_if_nesting_ = 65;

    /**
     * @brief Current conditional nesting depth. Recommended range: [0, max_if_nesting_].
     */
    int if_depth_;

    /**
     * @brief Tracks whether an else branch has already appeared at each nesting level.
     */
    bool else_seen_[max_if_nesting_];

    /**
     * @brief Index of the active conditional branch-tracking slot.
     */
    int else_tracker_;

    class TMacroInput;

    class TMarkerInput;

    class TZeroInput;

    /**
     * @brief Owned active input sources, with the currently scanned source at the back.
     */
    TVector<TInput*> input_stack_;

    /**
     * @brief Whether the next version directive must be diagnosed as misplaced.
     */
    bool error_on_version_;

    /**
     * @brief Whether a version directive has already been processed.
     */
    bool version_seen_;

    /**
     * @brief Borrowed include resolver. Must outlive the preprocessing context.
     */
    TShader::Includer& includer_;

    /**
     * @brief Parses a macro definition and checks any previous definition for compatibility.
     *
     * @param ppToken Token storage used while scanning. Pointer arguments must be non-null; the
     * active operation determines which token fields are updated.
     * @return Next token code, newline at a directive boundary, or EndOfInput when the input is
     * exhausted.
     */
    int CPPdefine(TPpToken* ppToken);

    /**
     * @brief Marks a named macro undefined and rejects trailing directive tokens.
     *
     * @param ppToken Token storage used while scanning. Pointer arguments must be non-null; the
     * active operation determines which token fields are updated.
     * @return Next token code, newline at a directive boundary, or EndOfInput when the input is
     * exhausted.
     */
    int CPPundef(TPpToken* ppToken);

    /**
     * @brief Skips an inactive conditional region to the matching branch or end directive.
     *
     * @param matchelse Whether a matching else or elif may end the skipped conditional region.
     * @param ppToken Token storage used while scanning. Pointer arguments must be non-null; the
     * active operation determines which token fields are updated.
     * @return Next token code, newline at a directive boundary, or EndOfInput when the input is
     * exhausted.
     */
    int CPPelse(int matchelse, TPpToken* ppToken);

    /**
     * @brief Consumes and diagnoses unexpected tokens after a preprocessing directive.
     *
     * @param contextAtom Directive atom used to identify the diagnostic context.
     * @param ppToken Token storage used while scanning. Pointer arguments must be non-null; the
     * active operation determines which token fields are updated.
     * @param token Current token code; punctuation uses its character code and other tokens use
     * PP_ATOM values.
     * @return Next token code, newline at a directive boundary, or EndOfInput when the input is
     * exhausted.
     */
    int ExtraTokenCheck(int contextAtom, TPpToken* ppToken, int token);

    /**
     * @brief Evaluates a conditional expression using the requested operator precedence.
     *
     * @param token Current token code; punctuation uses its character code and other tokens use
     * PP_ATOM values.
     * @param precedence Lowest binary-operator precedence accepted by this recursive evaluation
     * step.
     * @param shortCircuit Whether this branch is parsed without evaluating its operators.
     * @param res Output integer expression value; consult err before using it after an error.
     * @param err Error flag set when expression parsing or evaluation encounters an error.
     * @param ppToken Token storage used while scanning. Pointer arguments must be non-null; the
     * active operation determines which token fields are updated.
     * @return Next token code, newline at a directive boundary, or EndOfInput when the input is
     * exhausted.
     */
    int Eval(int token, int precedence, bool shortCircuit, int& res, bool& err, TPpToken* ppToken);

    /**
     * @brief Expands one expression token with ES undefined-name and short-circuit rules.
     * @param token Current token code.
     * @param skip Whether evaluation of this operand is skipped.
     * @param error Error flag set by malformed expansion or an active ES undefined identifier.
     * @param ppToken Non-null mutable token storage.
     * @return Expanded token code, leaving defined operands untouched.
     */
    int ExpandExpressionToken(int token, bool skip, bool& error, TPpToken* ppToken);

    /**
     * @brief Evaluates host-width integer arithmetic without narrowing to shader integer types.
     * @param token Initial token code.
     * @param minimum Lowest binding strength accepted by this parse step.
     * @param skip Whether this operand is parsed without arithmetic evaluation.
     * @param value Output signed or unsigned integer value.
     * @param error Error flag set by invalid syntax or evaluated arithmetic.
     * @param ppToken Non-null mutable token storage.
     * @return First token after the parsed expression.
     */
    int EvalInteger(
        int        token,
        int        minimum,
        bool       skip,
        PpInteger& value,
        bool&      error,
        TPpToken*  ppToken);

    /**
     * @brief Active strict expression parse depth, used to diagnose resource exhaustion safely.
     */
    int expression_depth_ = 0;

    /**
     * @brief Expands and evaluates one conditional-expression operand.
     *
     * @param token Current token code; punctuation uses its character code and other tokens use
     * PP_ATOM values.
     * @param shortCircuit Whether this branch is parsed without evaluating its operators.
     * @param res Output integer expression value; consult err before using it after an error.
     * @param err Error flag set when expression parsing or evaluation encounters an error.
     * @param ppToken Token storage used while scanning. Pointer arguments must be non-null; the
     * active operation determines which token fields are updated.
     * @return Next token code, newline at a directive boundary, or EndOfInput when the input is
     * exhausted.
     */
    int EvalToToken(int token, bool shortCircuit, int& res, bool& err, TPpToken* ppToken);

    /**
     * @brief Evaluates an if expression and enters or skips the corresponding conditional branch.
     *
     * @param ppToken Token storage used while scanning. Pointer arguments must be non-null; the
     * active operation determines which token fields are updated.
     * @return Next token code, newline at a directive boundary, or EndOfInput when the input is
     * exhausted.
     */
    int CPPif(TPpToken* ppToken);

    /**
     * @brief Checks macro existence and enters or skips an ifdef or ifndef branch.
     *
     * @param defined Nonzero for ifdef; zero for the inverse ifndef test.
     * @param ppToken Token storage used while scanning. Pointer arguments must be non-null; the
     * active operation determines which token fields are updated.
     * @return Next token code, newline at a directive boundary, or EndOfInput when the input is
     * exhausted.
     */
    int CPPifdef(int defined, TPpToken* ppToken);

    /**
     * @brief Parses an include directive and asks the host to resolve its contents.
     *
     * @param ppToken Token storage used while scanning. Pointer arguments must be non-null; the
     * active operation determines which token fields are updated.
     * @return Next token code, newline at a directive boundary, or EndOfInput when the input is
     * exhausted.
     */
    int CPPinclude(TPpToken* ppToken);

    /**
     * @brief Evaluates a line directive and updates logical source locations.
     *
     * @param ppToken Token storage used while scanning. Pointer arguments must be non-null; the
     * active operation determines which token fields are updated.
     * @return Next token code, newline at a directive boundary, or EndOfInput when the input is
     * exhausted.
     */
    int CPPline(TPpToken* ppToken);

    /**
     * @brief Collects an error-directive message and records a preprocessing error.
     *
     * @param ppToken Token storage used while scanning. Pointer arguments must be non-null; the
     * active operation determines which token fields are updated.
     * @return Next token code, newline at a directive boundary, or EndOfInput when the input is
     * exhausted.
     */
    int CPPerror(TPpToken* ppToken);

    /**
     * @brief Collects pragma tokens and forwards the directive to the host.
     *
     * @param ppToken Token storage used while scanning. Pointer arguments must be non-null; the
     * active operation determines which token fields are updated.
     * @return Next token code, newline at a directive boundary, or EndOfInput when the input is
     * exhausted.
     */
    int CPPpragma(TPpToken* ppToken);

    /**
     * @brief Parses a language version directive and reports malformed or misplaced declarations.
     *
     * @param ppToken Token storage used while scanning. Pointer arguments must be non-null; the
     * active operation determines which token fields are updated.
     * @return Next token code, newline at a directive boundary, or EndOfInput when the input is
     * exhausted.
     */
    int CPPversion(TPpToken* ppToken);

    /**
     * @brief Parses an extension directive and updates its host-side behavior.
     *
     * @param ppToken Token storage used while scanning. Pointer arguments must be non-null; the
     * active operation determines which token fields are updated.
     * @return Next token code, newline at a directive boundary, or EndOfInput when the input is
     * exhausted.
     */
    int CPPextension(TPpToken* ppToken);

    /**
     * @brief Dispatches one directive after a number sign and consumes the rest of its line.
     *
     * @param ppToken Token storage used while scanning. Pointer arguments must be non-null; the
     * active operation determines which token fields are updated.
     * @return Next token code, newline at a directive boundary, or EndOfInput when the input is
     * exhausted.
     */
    int ReadCPPline(TPpToken* ppToken);

    /**
     * @brief Reads an include header name up to its closing delimiter.
     *
     * @param ppToken Token storage used while scanning. Pointer arguments must be non-null; the
     * active operation determines which token fields are updated.
     * @param delimit Closing quote or angle bracket that terminates the include header name.
     * @return Next token code, newline at a directive boundary, or EndOfInput when the input is
     * exhausted.
     */
    int ScanHeaderName(TPpToken* ppToken, char delimit);

    /**
     * @brief Expands a macro argument into an independently owned token stream.
     *
     * The returned stream is released by the macro input that takes ownership of it. Diagnostics
     * are recorded in the host context.
     *
     * @param arg Borrowed argument token stream to prescan; its replay position is consumed.
     * @param ppToken Token storage used while scanning. Pointer arguments must be non-null; the
     * active operation determines which token fields are updated.
     * @param newLineOkay Whether macro argument scanning may consume newline tokens.
     * @return New token stream owned by the caller, or null if prescanning cannot complete.
     */
    TokenStream* PrescanMacroArg(TokenStream& arg, TPpToken* ppToken, bool newLineOkay);

    /**
     * @brief Expands a macro token, preserves recursion rules and enforces the nesting limit.
     *
     * A depth guard bounds recursive prescanning to max_macro_expand_depth_; exceeding the limit
     * records an error instead of recursing indefinitely.
     *
     * @param ppToken Token storage used while scanning. Pointer arguments must be non-null; the
     * active operation determines which token fields are updated.
     * @param expandUndef Whether an undefined identifier should expand to integer zero.
     * @param newLineOkay Whether macro argument scanning may consume newline tokens.
     * @return Expansion status distinguishing no match, expansion, undefined expansion and an
     * error.
     */
    MacroExpandResult MacroExpand(TPpToken* ppToken, bool expandUndef, bool newLineOkay);

    /**
     * @brief Pushes a replayable token stream with the requested pasting and expansion state.
     *
     * @param ts Borrowed token stream; must remain valid until the pushed input is removed.
     * @param prepasting Whether the final replayed token inherits a paste from the enclosing
     * stream.
     * @param expanded Whether tokens in the replayed stream have already undergone macro expansion.
     */
    void PushTokenStreamInput(TokenStream& ts, bool prepasting = false, bool expanded = false);

    /**
     * @brief Pushes a single token back onto the preprocessing input stack.
     *
     * @param token Current token code; punctuation uses its character code and other tokens use
     * PP_ATOM values.
     * @param ppToken Token storage used while scanning. Pointer arguments must be non-null; the
     * active operation determines which token fields are updated.
     */
    void UngetToken(int token, TPpToken* ppToken);

    class TTokenInput;

    class TUngotTokenInput;

    class TStringInput;

    class TokenizableIncludeFile;

    /**
     * @brief Declares the upstream string-scanning hook retained by the preprocessing context.
     *
     * Retained upstream declaration without a standalone implementation; normal source input uses
     * TStringInput.
     *
     * @param s Borrowed mutable source buffer for this retained upstream declaration; unused by the
     * standalone entry point.
     * @return Next token code, newline at a directive boundary, or EndOfInput when the input is
     * exhausted.
     */
    int ScanFromString(char* s);

    /**
     * @brief Reports an unterminated conditional group at end of input.
     */
    void MissingEndifCheck();

    /**
     * @brief Returns a quote token in GLSL mode; retains upstream character decoding for the unused
     * HLSL mode.
     *
     * Retained upstream hook; GLSL character literals are not enabled by the standalone entry
     * point.
     *
     * @param ppToken Token storage used while scanning. Pointer arguments must be non-null; the
     * active operation determines which token fields are updated.
     * @return Next token code, newline at a directive boundary, or EndOfInput when the input is
     * exhausted.
     */
    int CharacterLiteral(TPpToken* ppToken);

    /**
     * @brief Tracks an activated include result and its entry nesting level.
     *
     * @param result Non-null include result retained until the matching pop_include call.
     */
    void Push_include(TShader::Includer::IncludeResult* result) {
        include_stack_.push(result);
        include_conditional_depths_.push({if_depth_, else_tracker_});
    }

    /**
     * @brief Releases the active include result and restores the enclosing source name.
     */
    void Pop_include() {
        TShader::Includer::IncludeResult* include  = include_stack_.top();
        const auto                        boundary = include_conditional_depths_.top();
        if (if_depth_ != boundary.first || else_tracker_ != boundary.second) {
            TSourceLoc loc = parse_context_.GetCurrentLoc();
            loc.name_      = NewPoolTString(include->header_name_.c_str());
            loc.line_      = std::count(include->text_.begin(), include->text_.end(), '\n') + 1;
            parse_context_.PpError(
                loc,
                Text::kUnbalancedConditionalDirectivesInInclude,
                Text::kDirectiveInclude,
                Text::kEmpty);
            if_depth_     = boundary.first;
            else_tracker_ = boundary.second;
        }
        include_conditional_depths_.pop();
        include_stack_.pop();
        includer_.ReleaseInclude(include);
    }

    /**
     * @brief Whether source scanning is currently inside a comment.
     */
    bool in_comment_;

    /**
     * @brief Request-owned, NUL-terminated logical filename of the root shader source.
     */
    const char* root_file_name_;

    /**
     * @brief Active include results retained until their input sources are removed.
     */
    std::stack<TShader::Includer::IncludeResult*, TVector<TShader::Includer::IncludeResult*>>
        include_stack_;

    /**
     * @brief Conditional nesting boundaries captured independently for each active include.
     */
    std::stack<std::pair<int, int>, TVector<std::pair<int, int>>> include_conditional_depths_;

    /**
     * @brief Whether string scanning must preserve escape characters literally.
     */
    bool disable_escape_sequences_;

    /**
     * @brief Current mutually recursive macro-expansion depth.
     */
    int macro_expand_depth_ = 0;

    /**
     * @brief Maximum recursive macro-expansion depth before a diagnostic is emitted.
     */
    static constexpr int max_macro_expand_depth_ = 200;

    /**
     * @brief Whether the scanner is skipping an inactive conditional branch.
     */
    bool in_else_skip_;
};

}

#endif
