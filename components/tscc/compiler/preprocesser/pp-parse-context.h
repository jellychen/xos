/**
 * @file pp-parse-context.h
 * @brief Provides standalone version, extension, diagnostic and output services.
 */

#ifndef TSCC_PP_PARSE_CONTEXT_H
#define TSCC_PP_PARSE_CONTEXT_H

#include <array>
#include <functional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "pp-common-types.h"
#include "pp-preprocess-intermediate.h"
#include "pp-scan.h"
#include "pp-shader.h"
#include "pp-extension-directive.h"

namespace XOS::TSCC::PP {

class PPOutputState;

/**
 * @brief Provides standalone version, extension, diagnostic and output services.
 */
class TParseContextBase {
public:

    /**
     * @brief Defer language-version and extension-support validation to the downstream compiler.
     * Directive syntax is still checked.
     */
    bool preprocess_only_ = false;

    /**
     * @brief Whether complete preprocessing numbers must be retained for later expression parsing.
     */
    bool expression_numbers_ = false;

    /**
     * @brief Whether an active non-directive user token has already been emitted.
     */
    bool seen_source_token_ = false;

    /**
     * @brief Use Mesa glcpp host rules: preserve extension directives, accept preprocessing numbers
     * and macro-generated defined, and expand location built-ins before pasting.
     */
    bool mesa_compatibility_ = false;

    /**
     * @brief Matches pinned glslang validation and extension capability policies when selected.
     */
    bool glslang_compatibility_ = false;

    /**
     * @brief Source stage following the public ShaderStage numeric values.
     */
    int stage_ = 0;

    /**
     * @brief Minor version of SPIR-V 1.x, or -1 for ordinary GLSL source processing.
     */
    int spirv_minor_version_ = -1;

    /**
     * @brief Borrowed compatible-output formatter, present only for its enclosing request scope.
     */
    PPOutputState* output_state_ = nullptr;

    /**
     * @brief Leave backslash-newline sequences unspliced, including inside comments. Overrides all
     * continuation policies.
     */
    bool disable_line_continuations_ = false;

    /**
     * @brief Splice backslash-newline in line comments even in older language versions, as required
     * by WebGL source processing.
     */
    bool allow_comment_continuations_ = false;

    /**
     * @brief Reject macro-generated defined operators for hosts such as the WebGL validator.
     */
    bool reject_macro_defined_ = false;

    /**
     * @brief User source index whose missing final newline was normalized, or -1 when absent.
     */
    int synthetic_newline_source_ = -1;

    /**
     * @brief Physical final line of synthetic_newline_source_, used for upstream -E EOF policy.
     */
    size_t synthetic_newline_line_ = 0;

    /**
     * @brief Explicit host override disabling active #include directives.
     */
    bool disable_includes_ = false;

    /**
     * @brief Active extension directives collected in processing order, independently of output.
     */
    std::vector<ExtensionDirective> extension_directives_;

    /**
     * @brief Names installed by the host before source, tracked separately from builtins.
     */
    TSet<std::string_view, std::less<>> external_defines_;

    /**
     * @brief External names whose active source redefinition and undefinition are forbidden.
     */
    TSet<std::string_view, std::less<>> protected_defines_;

    /**
     * @brief Requested or selected GLSL language version, retained even when invalid for diagnostic
     * reporting.
     */
    int version_;

    /**
     * @brief Selected desktop or ES language profile.
     */
    EProfile profile_;

    /**
     * @brief Standalone source-language hooks; no compiler AST or SPIR-V is constructed.
     */
    PreprocessIntermediate intermediate_;

    /**
     * @brief Accumulated preprocessing errors and warnings.
     */
    std::string diagnostics_;

    /**
     * @brief Borrowed destination receiving preprocessed output for the current request.
     */
    std::string& output_;

    /**
     * @brief Number of preprocessing errors recorded so far. Recommended range: non-negative.
     */
    int errors_ = 0;

    /**
     * @brief Host-supported extension names. A supported extension is not necessarily enabled.
     */
    TSet<std::string_view, std::less<>> supported_;

    /**
     * @brief Requested enable, require, warn or disable behavior indexed by extension name.
     */
    TMap<std::string, std::string, std::less<>> behaviors_;

    /**
     * @brief Initializes standalone preprocessing services for a language version and profile.
     *
     * @param v Numeric GLSL language version, such as 100, 300 or 460.
     * @param p GLSL language profile used for version and feature checks.
     * @param output Destination that outlives the context and its include handlers.
     */
    TParseContextBase(int v, EProfile p, std::string& output)
        : version_(v), profile_(p), output_(output) {
    }

    /**
     * @brief Reports that this standalone host always uses GLSL preprocessing rules.
     *
     * @return Always false; this library exposes only GLSL and GLSL ES preprocessing.
     */
    bool IsReadingHLSL() const {
        return false;
    }

    /**
     * @brief Checks whether the selected language profile is GLSL ES.
     *
     * @return True when profile_ is E_ES_PROFILE.
     */
    bool IsEsProfile() const {
        return profile_ == E_ES_PROFILE;
    }

    /**
     * @brief Reports that permissive preprocessing error recovery is disabled.
     *
     * @return Always false; preprocessing diagnostics use strict language rules.
     */
    bool RelaxedErrors() const {
        return false;
    }

    /**
     * @brief Returns the source scanner currently attached to this host context.
     *
     * @return Borrowed scanner pointer, possibly null before a scanner is attached.
     */
    TInputScanner* GetScanner() {
        return scanner_;
    }

    /**
     * @brief Selects the scanner used by location queries and line directives.
     *
     * @param s Borrowed source scanner; must outlive every input object referring to it.
     */
    void SetScanner(TInputScanner* s) {
        scanner_ = s;
    }

    /**
     * @brief Returns the logical location of the currently attached source scanner.
     *
     * @return Borrowed reference to the attached scanner location; a scanner must be attached.
     */
    const TSourceLoc& GetCurrentLoc() const {
        return scanner_->GetSourceLoc();
    }

    /**
     * @brief Updates the attached scanner logical line number.
     *
     * @param n Logical source coordinate assigned to the corresponding scanner or location field.
     * @param sourceIndex Physical source index to update; negative selects the current source.
     */
    void SetCurrentLine(int n, int sourceIndex = -1) {
        scanner_->SetLine(n, sourceIndex);
    }

    /**
     * @brief Updates the attached scanner logical source-string number.
     *
     * @param n Logical source coordinate assigned to the corresponding scanner or location field.
     * @param sourceIndex Physical source index to update; negative selects the current source.
     */
    void SetCurrentString(int n, int sourceIndex = -1) {
        scanner_->SetString(n, sourceIndex);
    }

    /**
     * @brief Sets a pooled filename on the attached source scanner.
     *
     * @param n Non-null NUL-terminated filename copied to the current thread pool.
     * @param sourceIndex Physical source index to update; negative selects the current source.
     */
    void SetCurrentSourceName(const char* n, int sourceIndex = -1) {
        if (sourceIndex < 0) {
            scanner_->SetFile(n);
        } else {
            scanner_->SetFile(n, sourceIndex);
        }
    }

    /**
     * @brief Updates the attached scanner logical column.
     *
     * @param n Logical source coordinate assigned to the corresponding scanner or location field.
     */
    void SetCurrentColumn(int n) {
        scanner_->SetColumn(n);
    }

    /**
     * @brief Appends a formatted preprocessing error and increments the error count.
     *
     * @param l Source location attached to the diagnostic.
     * @param r Non-null NUL-terminated diagnostic reason.
     * @param t Non-null NUL-terminated token or directive label.
     * @param f Printf-style detail format; an empty string adds no detail.
     * @param ... Formatting arguments matching the printf-style detail format.
     */
    void PpError(const TSourceLoc& l, const char* r, const char* t, const char* f, ...);

    /**
     * @brief Appends a formatted preprocessing warning without failing the request.
     *
     * @param l Source location attached to the diagnostic.
     * @param r Non-null NUL-terminated diagnostic reason.
     * @param t Non-null NUL-terminated token or directive label.
     * @param f Printf-style detail format; an empty string adds no detail.
     * @param ... Formatting arguments matching the printf-style detail format.
     */
    void PpWarn(const TSourceLoc& l, const char* r, const char* t, const char* f, ...);

    /**
     * @brief Defers full language-profile feature validation to the compiler stage.
     *
     * This adapter deliberately performs no compiler-stage semantic validation. Preprocessing
     * syntax and preprocessing-specific extension checks are handled separately.
     *
     * @param l Borrowed logical source location used for initialization or diagnostics.
     * @param mask Bitmask of language profiles to which the feature requirement applies.
     * @param feature Borrowed NUL-terminated feature label used in diagnostics.
     */
    void RequireProfile(const TSourceLoc& l, int mask, const char* feature);

    /**
     * @brief Reports enabled-extension warnings while deferring semantic feature validation.
     *
     * Full shader feature validation belongs to the downstream compiler. This adapter only records
     * warnings for extensions configured with warn behavior.
     *
     * @param l Borrowed logical source location used for initialization or diagnostics.
     * @param mask Bitmask of language profiles to which the feature requirement applies.
     * @param minimum Minimum language version for the feature in the selected profiles.
     * @param count Number of entries in the borrowed extension-name array; must be nonnegative.
     * @param extensions Borrowed array of alternative extension names; at least one enabled entry
     * satisfies the requirement.
     * @param feature Borrowed NUL-terminated feature label used in diagnostics.
     */
    void ProfileRequires(
        const TSourceLoc&  l,
        int                mask,
        int                minimum,
        int                count,
        const char* const* extensions,
        const char*        feature);

    /**
     * @brief Reports enabled-extension warnings while deferring semantic feature validation.
     *
     * Full shader feature validation belongs to the downstream compiler. This adapter only records
     * warnings for extensions configured with warn behavior.
     *
     * @param l Borrowed logical source location used for initialization or diagnostics.
     * @param mask Bitmask of language profiles to which the feature requirement applies.
     * @param minimum Minimum language version for the feature in the selected profiles.
     * @param extension Borrowed NUL-terminated extension name to query or require.
     * @param feature Borrowed NUL-terminated feature label used in diagnostics.
     */
    void ProfileRequires(
        const TSourceLoc& l,
        int               mask,
        int               minimum,
        const char*       extension,
        const char*       feature);

    /**
     * @brief Checks whether a supported extension currently has an enabled or warning behavior.
     *
     * @param extension Borrowed NUL-terminated extension name to query or require.
     * @return True if the extension is supported and its current behavior enables or warns on its
     * use.
     */
    bool ExtensionTurnedOn(const char* extension) const;

    /**
     * @brief Applies preprocessing-only extension warning checks.
     *
     * @param l Borrowed logical source location used for initialization or diagnostics.
     * @param n Number of entries in the borrowed extension-name array; must be nonnegative.
     * @param ext Borrowed array of alternative extension names; at least one enabled entry
     * satisfies the requirement.
     * @param f Borrowed NUL-terminated feature label used in extension diagnostics.
     */
    void RequireExtensions(const TSourceLoc& l, int n, const char* const* ext, const char* f);

    /**
     * @brief Requires at least one of the listed extensions for a preprocessing operation.
     *
     * @param l Borrowed logical source location used for initialization or diagnostics.
     * @param n Number of entries in the borrowed extension-name array; must be nonnegative.
     * @param e Borrowed array of alternative extension names; at least one enabled entry satisfies
     * the requirement.
     * @param f Borrowed NUL-terminated feature label used in extension diagnostics.
     */
    void PpRequireExtensions(const TSourceLoc& l, int n, const char* const* e, const char* f) {
        CheckPpExtensions(l, n, e, f);
    }

    /**
     * @brief Requires at least one of the listed extensions for a preprocessing operation.
     *
     * @tparam N Number of extension names in the fixed-size array.
     * @param l Borrowed logical source location used for initialization or diagnostics.
     * @param e Borrowed array of alternative extension names; at least one enabled entry satisfies
     * the requirement.
     * @param f Borrowed NUL-terminated feature label used in extension diagnostics.
     */
    template <size_t N>
    void
    PpRequireExtensions(const TSourceLoc& l, const std::array<const char*, N>& e, const char* f) {
        CheckPpExtensions(l, static_cast<int>(N), e.data(), f);
    }

    /**
     * @brief Applies preprocessing-only extension warnings for double-precision literals.
     *
     * @param l Borrowed logical source location used for initialization or diagnostics.
     * @param f Borrowed NUL-terminated feature label used in extension diagnostics.
     */
    void DoubleCheck(const TSourceLoc& l, const char* f);

    /**
     * @brief Applies preprocessing-only extension warnings for half-precision literals.
     *
     * @param l Borrowed logical source location used for initialization or diagnostics.
     * @param f Borrowed NUL-terminated feature label used in extension diagnostics.
     * @param builtin Whether the literal belongs to trusted built-in source rather than user
     * source.
     */
    void Float16Check(const TSourceLoc& l, const char* f, bool builtin = false);

    /**
     * @brief Diagnoses reserved macro names while allowing the trusted built-in preamble.
     *
     * @param loc Source location used for emitted text or diagnostics; borrowed for the call.
     * @param identifier Borrowed NUL-terminated macro name to check for reserved spellings.
     * @param op Borrowed NUL-terminated directive or operation label included in reserved-name
     * diagnostics.
     */
    void ReservedPpErrorCheck(const TSourceLoc& loc, const char* identifier, const char* op);

    /**
     * @brief Reports whether the selected language version permits a line continuation.
     *
     * @param loc Source location used for emitted text or diagnostics; borrowed for the call.
     * @param endOfComment Whether this continuation occurs at the end of a line comment.
     * @return Whether the current language permits the continuation. End-of-comment cases may
     * additionally emit a warning.
     */
    bool LineContinuationCheck(const TSourceLoc& loc, bool endOfComment);

    /**
     * @brief Checks whether a line directive numbers its following line in the selected language.
     *
     * @return True for ES profiles or desktop version 330 and later; false for earlier desktop
     * versions.
     */
    bool LineDirectiveShouldSetNextLine() const {
        return IsEsProfile() || version_ >= 330;
    }

    /**
     * @brief Preserves a version directive in output and checks the selected version.
     *
     * @param line Logical source line number associated with the directive or output position.
     * @param v Numeric GLSL language version, such as 100, 300 or 460.
     * @param p Borrowed NUL-terminated text read during this operation.
     */
    void NotifyVersion(int line, int v, const char* p);

    /**
     * @brief Accepts the error-directive callback without duplicating its diagnostic.
     *
     * @param line Logical source line number associated with the directive or output position.
     * @param message Borrowed NUL-terminated error message or expected diagnostic substring.
     */
    void NotifyErrorDirective(int line, const char* message);

    /**
     * @brief Preserves an extension directive in the emitted source.
     *
     * @param loc Exact logical source location captured at the directive.
     * @param ext Borrowed NUL-terminated extension name.
     * @param behavior Borrowed NUL-terminated extension behavior: require, enable, warn or disable.
     */
    void NotifyExtensionDirective(const TSourceLoc& loc, const char* ext, const char* behavior);

    /**
     * @brief Preserves a line directive and resynchronizes output locations.
     *
     * @param cur Logical line at which the directive was encountered.
     * @param line Logical source line number associated with the directive or output position.
     * @param hasFile Whether the directive explicitly specifies a source number or filename.
     * @param file Numeric source-string identifier supplied by the line directive.
     * @param name Borrowed NUL-terminated spelling used by this operation.
     */
    void NotifyLineDirective(int cur, int line, bool hasFile, int file, const char* name);

    /**
     * @brief Validates and stores an extension behavior requested by a directive.
     *
     * @param line Logical source line number associated with the directive or output position.
     * @param ext Borrowed NUL-terminated extension name.
     * @param behavior Borrowed NUL-terminated extension behavior: require, enable, warn or disable.
     */
    void UpdateExtensionBehavior(int line, const char* ext, const char* behavior);

    /**
     * @brief Preserves collected pragma tokens in the emitted source.
     *
     * @param loc Source location used for emitted text or diagnostics; borrowed for the call.
     * @param tokens Collected pragma tokens, borrowed while the directive is emitted.
     */
    void HandlePragma(const TSourceLoc& loc, const TVector<TString>& tokens);

    /**
     * @brief Appends a complete directive on its own output line.
     *
     * @param text Source or output text borrowed for the duration of the operation.
     */
    void Directive(const std::string& text);

    /**
     * @brief Emits one token with safe spacing and synchronized logical source locations.
     *
     * @param loc Source location used for emitted text or diagnostics; borrowed for the call.
     * @param text Source or output text borrowed for the duration of the operation.
     */
    void AppendToken(const TSourceLoc& loc, const char* text);

    /**
     * @brief Resynchronizes emitted line and source numbers without unbounded blank-line padding.
     *
     * @param line Logical source line number associated with the directive or output position.
     * @param source Logical source-string number to associate with the output position.
     */
    void AlignOutput(int line, int source);

private:

    /**
     * @brief Source scanner used for token locations and line-control directives.
     */
    TInputScanner* scanner_ = nullptr;

    /**
     * @brief Logical line number associated with the next emitted output token.
     */
    int64_t output_line_ = 1;

    /**
     * @brief Logical source-string number associated with the next emitted output token.
     */
    int output_string_ = 0;

    /**
     * @brief Reports an error unless at least one required preprocessing extension is enabled.
     *
     * @param l Borrowed logical source location used for initialization or diagnostics.
     * @param n Number of entries in the borrowed extension-name array; must be nonnegative.
     * @param extensions Borrowed array of alternative extension names; at least one enabled entry
     * satisfies the requirement.
     * @param feature Borrowed NUL-terminated feature label used in diagnostics.
     */
    void CheckPpExtensions(
        const TSourceLoc&  l,
        int                n,
        const char* const* extensions,
        const char*        feature);

    /**
     * @brief Appends one location-qualified diagnostic using a printf-style argument list.
     *
     * @param error True to record an error; false to record a warning.
     * @param loc Source location used for emitted text or diagnostics; borrowed for the call.
     * @param reason Borrowed NUL-terminated diagnostic summary.
     * @param token Borrowed NUL-terminated spelling of the diagnostic token.
     * @param format Borrowed printf-style format string for the additional diagnostic text.
     * @param args Initialized printf-style argument list consumed while formatting this diagnostic.
     */
    void Diagnostic(
        bool              error,
        const TSourceLoc& loc,
        const char*       reason,
        const char*       token,
        const char*       format,
        va_list           args);
};
}

#endif
