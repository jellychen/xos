/**
 * @file pp-output-state.h
 * @brief Retains compact source synchronization and reference-compatible output formatting state.
 */

#ifndef TSCC_PP_OUTPUT_STATE_H
#define TSCC_PP_OUTPUT_STATE_H

#include <cstdint>

#include "pp-common.h"
#include "pp-scan.h"
#include "pp-token.h"

namespace XOS::TSCC::PP {

/**
 * @brief Appends a string token payload between quotes already supplied by the caller.
 * @param output Request-owned destination.
 * @param value Decoded NUL-terminated token payload.
 * @param escape Whether to encode bytes that would change when lexed again.
 */
void PpAppendStringPayload(std::string& output, const char* value, bool escape);

/**
 * @brief Formats one borrowed preprocessing stream without function objects or token-name copies.
 */
class PPOutputState final {
public:

    /**
     * @brief Borrows the root scanner and output buffer for a single request.
     * @param scanner Root source scanner, retained throughout preprocessing and include callbacks.
     * @param output Request-owned destination receiving formatted bytes.
     * @param escape_strings Whether extension string tokens are going to another lexer.
     * @param separate_pragmas Whether to retain pragma token boundaries and directive line breaks
     * for a downstream parser.
     */
    PPOutputState(
        TInputScanner& scanner,
        std::string&   output,
        bool           escape_strings,
        bool           separate_pragmas);

    /**
     * @brief Emits one token with the reference frontend's spacing and indentation decisions.
     * @param kind Preprocessing token code.
     * @param token Borrowed spelling and logical coordinates returned by the preprocessor.
     */
    void Token(int kind, const TPpToken& token);

    /**
     * @brief Emits a retained version directive at its source line.
     * @param line Directive line.
     * @param version Numeric language version.
     * @param profile Optional profile spelling, or null.
     */
    void Version(int line, int version, const char* profile);

    /**
     * @brief Emits an extension directive in source order.
     * @param line Directive line.
     * @param name Extension name.
     * @param behavior Validated behavior spelling.
     */
    void Extension(int line, const char* name, const char* behavior);

    /**
     * @brief Emits a line-control directive and updates the synchronized logical line.
     * @param current Directive's original logical line.
     * @param next Requested line number.
     * @param has_file Whether a numeric or named source was explicitly provided.
     * @param file Numeric source number when name is null.
     * @param name Optional source filename.
     * @param sets_next Whether the language applies the number to the following line.
     */
    void Line(int current, int next, bool has_file, int file, const char* name, bool sets_next);

    /**
     * @brief Emits retained pragma operands with the reference's callback spelling.
     * @param line Directive line.
     * @param operands Borrowed pragma operand spellings.
     */
    void Pragma(int line, const TVector<TString>& operands);

    /**
     * @brief Preserves an active error directive in partial output.
     * @param line Directive line.
     * @param message Borrowed error-directive body.
     */
    void Error(int line, const char* message);

private:

    /**
     * @brief Separates physical source fragments and resets line synchronization on a transition.
     * @return Whether the most recently consumed physical source changed.
     */
    bool SynchronizeSource();

    /**
     * @brief Synchronizes the physical source and line before writing a directive.
     * @param line Directive's logical line.
     */
    void SynchronizeDirective(int line);

    /**
     * @brief Advances logical lines after the physical source has been synchronized.
     * @param line Logical destination line.
     * @return Whether a new line started.
     */
    bool AdvanceLine(int line);

    /**
     * @brief Borrowed root scanner; include scanners do not replace this identity source.
     */
    TInputScanner& scanner_;

    /**
     * @brief Borrowed pooled output destination.
     */
    std::string& output_;

    /**
     * @brief Whether to emit lexically safe spelling for extension string tokens.
     */
    bool escape_strings_;

    /**
     * @brief Whether to separate pragma operands that the parser will read again.
     */
    bool separate_pragmas_;

    /**
     * @brief Whether the parser needs a separator after a retained directive.
     */
    bool pending_directive_break_ = false;

    /**
     * @brief Last physical source index, initially unassigned.
     */
    int source_ = -1;

    /**
     * @brief Last synchronized logical line, widened to keep boundary arithmetic defined.
     */
    std::int64_t line_ = 0;

    /**
     * @brief Previous token kind; -1 means no token has been emitted.
     */
    int token_ = -1;

    /**
     * @brief Whether the previous identifier needs control-statement parenthesis spacing.
     */
    bool control_identifier_ = false;
};

}

#endif
