/**
 * @file pp-parse-context.cc
 * @brief Standalone diagnostic, extension and output formatting services.
 */

#include "pp-extensions.h"
#include "pp-strings.h"

#include "pp-parse-context.h"
#include "pp-compatibility-policy.h"
#include "pp-output-state.h"

#include <cstdarg>
#include <cstdio>
#include <cstring>

namespace XOS::TSCC::PP {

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
void TParseContextBase::Diagnostic(
    bool              error,
    const TSourceLoc& loc,
    const char*       reason,
    const char*       token,
    const char*       format,
    va_list           args) {
    if (error) {
        ++errors_;

        /**
         * @brief Match the reference's non-cascading error mode while allowing the current token
         * to finish; macro inputs already on the stack remain available for recovery.
         */
        if (glslang_compatibility_ && scanner_) {
            scanner_->SetEndOfInput();
        }
    }
    diagnostics_ += error ? Text::kErrorLabel : Text::kWarningLabel;
    diagnostics_ += loc.GetStringNameOrNum(false) + Text::kColon + std::to_string(loc.line_) +
                    Text::kLabelSeparator;
    if (*token) {
        diagnostics_ += std::string(token) + Text::kLabelSeparator;
    }
    diagnostics_ += reason;
    va_list copy;
    va_copy(copy, args);
    int length = std::vsnprintf(nullptr, 0, format, copy);
    va_end(copy);
    if (length > 0) {
        std::vector<char> text(static_cast<size_t>(length) + 1);
        std::vsnprintf(text.data(), text.size(), format, args);
        diagnostics_ += Text::kSpace;
        diagnostics_ += text.data();
    }
    diagnostics_ += '\n';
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
void TParseContextBase::PpError(
    const TSourceLoc& l,
    const char*       r,
    const char*       t,
    const char*       f,
    ...) {
    va_list args;
    va_start(args, f);
    Diagnostic(true, l, r, t, f, args);
    va_end(args);
}

/**
 * @brief Appends a formatted preprocessing warning without failing the request.
 *
 * @param l Source location attached to the diagnostic.
 * @param r Non-null NUL-terminated diagnostic reason.
 * @param t Non-null NUL-terminated token or directive label.
 * @param f Printf-style detail format; an empty string adds no detail.
 * @param ... Formatting arguments matching the printf-style detail format.
 */
void TParseContextBase::PpWarn(
    const TSourceLoc& l,
    const char*       r,
    const char*       t,
    const char*       f,
    ...) {
    va_list args;
    va_start(args, f);
    Diagnostic(false, l, r, t, f, args);
    va_end(args);
}

/**
 * @brief Defers full language-profile feature validation to the compiler stage.
 *
 * This adapter deliberately performs no compiler-stage semantic validation. Preprocessing syntax
 * and preprocessing-specific extension checks are handled separately.
 *
 * @param l Borrowed logical source location used for initialization or diagnostics.
 * @param mask Bitmask of language profiles to which the feature requirement applies.
 * @param feature Borrowed NUL-terminated feature label used in diagnostics.
 */
void TParseContextBase::RequireProfile(const TSourceLoc& l, int mask, const char* feature) {
    if (!(profile_ & mask) && !preprocess_only_ && !mesa_compatibility_) {
        PpError(l, Text::kNotSupportedInThisProfile, feature, Text::kEmpty);
    }
}

/**
 * @brief Checks whether a supported extension currently has an enabled or warning behavior.
 *
 * @param extension Borrowed NUL-terminated extension name to query or require.
 * @return True if the extension is supported and its current behavior enables or warns on its use.
 */
bool TParseContextBase::ExtensionTurnedOn(const char* extension) const {
    if (std::strcmp(extension, E_GL_GOOGLE_cpp_style_line_directive) == 0 &&
        (ExtensionTurnedOn(E_GL_GOOGLE_include_directive) ||
         (glslang_compatibility_ && ExtensionTurnedOn(E_GL_ARB_shading_language_include)))) {
        return true;
    }

    auto it = behaviors_.find(extension);
    return it != behaviors_.end() && it->second != Text::kDisable;
}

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
void TParseContextBase::ProfileRequires(
    const TSourceLoc&  l,
    int                mask,
    int                minimum,
    int                count,
    const char* const* extensions,
    const char*        feature) {
    if (!(profile_ & mask)) {
        return;
    }

    if (minimum > 0 && version_ >= minimum) {
        return;
    }
    for (int i = 0; i < count; ++i) {
        if (ExtensionTurnedOn(extensions[i])) {
            if (behaviors_[extensions[i]] == Text::kWarn) {
                PpWarn(l, Text::kExtensionUsed, feature, Text::kStringFormat, extensions[i]);
            }

            return;
        }
    }

    if (glslang_compatibility_ && !preprocess_only_ && !mesa_compatibility_) {
        PpError(l, Text::kNotSupportedForThisVersionOrEnabledExtensions, feature, Text::kEmpty);
    }
}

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
void TParseContextBase::ProfileRequires(
    const TSourceLoc& l,
    int               mask,
    int               minimum,
    const char*       extension,
    const char*       feature) {
    ProfileRequires(l, mask, minimum, extension ? 1 : 0, &extension, feature);
}

/**
 * @brief Applies preprocessing-only extension warning checks.
 *
 * @param l Borrowed logical source location used for initialization or diagnostics.
 * @param n Number of entries in the borrowed extension-name array; must be nonnegative.
 * @param ext Borrowed array of alternative extension names; at least one enabled entry satisfies
 * the requirement.
 * @param f Borrowed NUL-terminated feature label used in extension diagnostics.
 */
void TParseContextBase::RequireExtensions(
    const TSourceLoc&  l,
    int                n,
    const char* const* ext,
    const char*        f) {
    ProfileRequires(l, ~0, 0, n, ext, f);
}

/**
 * @brief Reports an error unless at least one required preprocessing extension is enabled.
 *
 * @param l Borrowed logical source location used for initialization or diagnostics.
 * @param n Number of entries in the borrowed extension-name array; must be nonnegative.
 * @param extensions Borrowed array of alternative extension names; at least one enabled entry
 * satisfies the requirement.
 * @param feature Borrowed NUL-terminated feature label used in diagnostics.
 */
void TParseContextBase::CheckPpExtensions(
    const TSourceLoc&  l,
    int                n,
    const char* const* extensions,
    const char*        feature) {
    for (int i = 0; i < n; ++i) {
        if (ExtensionTurnedOn(extensions[i])) {
            if (behaviors_[extensions[i]] == Text::kWarn) {
                PpWarn(l, Text::kExtensionUsed, feature, Text::kStringFormat, extensions[i]);
            }

            return;
        }
    }
    PpError(l, Text::kRequiredExtensionIsNotEnabled, feature, Text::kEmpty);
}

/**
 * @brief Applies preprocessing-only extension warnings for double-precision literals.
 *
 * @param l Borrowed logical source location used for initialization or diagnostics.
 * @param f Borrowed NUL-terminated feature label used in extension diagnostics.
 */
void TParseContextBase::DoubleCheck(const TSourceLoc& l, const char* f) {
    if (glslang_compatibility_) {
        const char* extensions[] = {E_GL_ARB_gpu_shader_fp64, Extension::kArbVertexAttrib64bit};
        ProfileRequires(
            l, E_CORE_PROFILE | E_COMPATIBILITY_PROFILE, 400, stage_ == 0 ? 2 : 1, extensions, f);
        return;
    }
    RequireProfile(l, ~E_ES_PROFILE, f);
    ProfileRequires(l, ~E_ES_PROFILE, 400, E_GL_ARB_gpu_shader_fp64, f);
}

/**
 * @brief Applies preprocessing-only extension warnings for half-precision literals.
 *
 * @param l Borrowed logical source location used for initialization or diagnostics.
 * @param f Borrowed NUL-terminated feature label used in extension diagnostics.
 * @param builtin Whether the literal belongs to trusted built-in source rather than user source.
 */
void TParseContextBase::Float16Check(const TSourceLoc& l, const char* f, bool builtin) {
    if (builtin) {
        return;
    }

    const char* extensions[] = {
        E_GL_AMD_gpu_shader_half_float,
        E_GL_EXT_shader_explicit_arithmetic_types,
        E_GL_EXT_shader_explicit_arithmetic_types_float16};
    RequireExtensions(l, 3, extensions, f);
}

/**
 * @brief Appends a complete directive on its own output line.
 *
 * @param text Source or output text borrowed for the duration of the operation.
 */
void TParseContextBase::Directive(const std::string& text) {
    if (!output_.empty() && output_.back() != '\n') {
        output_ += '\n';
        ++output_line_;
    }
    output_ += text + '\n';
    ++output_line_;
}

/**
 * @brief Resynchronizes emitted line and source numbers without unbounded blank-line padding.
 *
 * @param line Logical source line number associated with the directive or output position.
 * @param source Logical source-string number to associate with the output position.
 */
void TParseContextBase::AlignOutput(int line, int source) {
    if (line == output_line_ && source == output_string_) {
        return;
    }

    if (!output_.empty() && output_.back() != '\n') {
        output_ += '\n';
        ++output_line_;
    }

    if (source == output_string_ && line >= output_line_ && line - output_line_ <= 64) {
        output_.append(static_cast<size_t>(line - output_line_), '\n');
    } else {
        int directiveLine = LineDirectiveShouldSetNextLine() ? line : line - 1;
        Directive(
            Text::kLinePrefix + std::to_string(directiveLine) + Text::kSpace +
            std::to_string(source));
    }
    output_line_   = line;
    output_string_ = source;
}

/**
 * @brief Emits one token with safe spacing and synchronized logical source locations.
 *
 * @param loc Source location used for emitted text or diagnostics; borrowed for the call.
 * @param text Source or output text borrowed for the duration of the operation.
 */
void TParseContextBase::AppendToken(const TSourceLoc& loc, const char* text) {
    AlignOutput(loc.line_, loc.string_);
    if (!output_.empty() && output_.back() != '\n') {
        output_ += ' ';
    }
    output_ += text;
}

/**
 * @brief Preserves a version directive in output and checks the selected version.
 *
 * @param line Logical source line number associated with the directive or output position.
 * @param v Numeric GLSL language version, such as 100, 300 or 460.
 * @param p Borrowed NUL-terminated text read during this operation.
 */
void TParseContextBase::NotifyVersion(int line, int v, const char* p) {
    if (output_state_) {
        output_state_->Version(line, v, p);
        return;
    }

    if (v != version_ && !mesa_compatibility_) {
        PpError(
            GetCurrentLoc(),
            Text::kVersionDoesNotMatchSelectedLanguage,
            Text::kDirectiveVersion,
            Text::kEmpty);
    }

    AlignOutput(line, GetCurrentLoc().string_);
    Directive(
        Text::kVersionPrefix + std::to_string(v) +
        (p ? Text::kSpace + std::string(p) : Text::kEmpty));
}

/**
 * @brief Preserves an extension directive in the emitted source.
 *
 * @param loc Exact directive location, captured before scanning its arguments.
 * @param ext Borrowed NUL-terminated extension name.
 * @param behavior Borrowed NUL-terminated extension behavior: require, enable, warn or disable.
 */
void TParseContextBase::NotifyExtensionDirective(
    const TSourceLoc& loc,
    const char*       ext,
    const char*       behavior) {
    extension_directives_.push_back({ext, behavior, loc.GetStringNameOrNum(false), loc.line_});
    if (output_state_) {
        output_state_->Extension(loc.line_, ext, behavior);
        return;
    }
    AlignOutput(loc.line_, loc.string_);
    Directive(std::string(Text::kExtensionPrefix) + ext + Text::kExtensionSeparator + behavior);
}

/**
 * @brief Preserves a line directive and resynchronizes output locations.
 *
 * @param cur Logical line at which the directive was encountered.
 * @param line Logical source line number associated with the directive or output position.
 * @param hasFile Whether the directive explicitly specifies a source number or filename.
 * @param file Numeric source-string identifier supplied by the line directive.
 * @param name Borrowed NUL-terminated spelling used by this operation.
 */
void TParseContextBase::NotifyLineDirective(
    int         cur,
    int         line,
    bool        hasFile,
    int         file,
    const char* name) {
    if (output_state_) {
        output_state_->Line(cur, line, hasFile, file, name, LineDirectiveShouldSetNextLine());
        return;
    }
    AlignOutput(cur, output_string_);
    std::string text = Text::kLinePrefix + std::to_string(line);
    if (hasFile) {
        text += name ? Text::kSpaceQuote + std::string(name) + Text::kQuote
                     : Text::kSpace + std::to_string(file);
    }
    Directive(text);
    output_line_ = LineDirectiveShouldSetNextLine() ? line : static_cast<int64_t>(line) + 1;
    if (hasFile && !name) {
        output_string_ = file;
    }
}

/**
 * @brief Validates and stores an extension behavior requested by a directive.
 *
 * @param line Logical line containing the extension directive.
 * @param ext Borrowed NUL-terminated extension name.
 * @param behavior Borrowed NUL-terminated extension behavior: require, enable, warn or disable.
 */
void TParseContextBase::UpdateExtensionBehavior(int line, const char* ext, const char* behavior) {
    TSourceLoc loc = GetCurrentLoc();
    if (seen_source_token_ && !preprocess_only_ && !mesa_compatibility_ &&
        !glslang_compatibility_) {
        PpError(
            loc,
            Text::kExtensionDirectiveMustOccurBeforeNonPreprocessorTokens,
            Text::kDirectiveExtension,
            Text::kEmpty);
    }
    loc.line_           = line;
    const std::string b = behavior;
    if (b != Text::kEnable && b != Text::kRequire && b != Text::kWarn && b != Text::kDisable) {
        PpError(
            loc,
            Text::kInvalidExtensionBehavior,
            Text::kDirectiveExtension,
            Text::kStringFormat,
            behavior);
        return;
    }

    if (glslang_compatibility_) {
        const std::string_view name(ext);
        const bool             mesh_nv  = name == Extension::kNvMeshShader;
        const bool             mesh_ext = name == Extension::kExtMeshShader;

        if (mesh_nv || mesh_ext) {
            if (stage_ != 1 && stage_ != 12 && stage_ != 13) {
                PpError(
                    loc,
                    Text::kMeshExtensionIsUnavailableInThisShaderStage,
                    Text::kDirectiveExtension,
                    Text::kStringFormat,
                    ext);
            }

            ProfileRequires(loc, E_CORE_PROFILE, 450, nullptr, Text::kDirectiveExtensionMeshShader);
            ProfileRequires(loc, E_ES_PROFILE, 320, nullptr, Text::kDirectiveExtensionMeshShader);

            if (ExtensionTurnedOn(mesh_nv ? Extension::kExtMeshShader : Extension::kNvMeshShader)) {
                PpError(
                    loc,
                    Text::kConflictingMeshShaderExtensions,
                    Text::kDirectiveExtension,
                    Text::kStringFormat,
                    ext);
            }
        }
    }

    const std::string_view name(ext);
    if (glslang_compatibility_ || spirv_minor_version_ >= 0) {
        const int minimum = name == Extension::kNvCooperativeMatrix2 ? 6
                            : name == Extension::kExtRayTracing ||
                                    name == Extension::kNvRayTracingMotionBlur ||
                                    name == Extension::kExtMeshShader
                                ? 4
                                : -1;
        if (spirv_minor_version_ < minimum && (b == Text::kRequire || b == Text::kEnable)) {
            PpError(
                loc,
                spirv_minor_version_ < 0 ? Text::kExtensionRequiresASpirVTarget
                                         : Text::kExtensionRequiresANewerSpirVTarget,
                Text::kDirectiveExtension,
                Text::kStringFormat,
                ext);
        }
        if (spirv_minor_version_ >= 0 && name == Extension::kArbBindlessTexture) {
            PpError(
                loc,
                Text::kExtensionIsUnavailableForSpirVTargets,
                Text::kDirectiveExtension,
                Text::kStringFormat,
                ext);
        }
    }

    if (std::strcmp(ext, Text::kAll) == 0) {
        if (b == Text::kEnable || b == Text::kRequire) {
            PpError(
                loc, Text::kAllOnlyAllowsWarnOrDisable, Text::kDirectiveExtension, Text::kEmpty);
            return;
        }
        for (const auto& e : supported_) {
            behaviors_[std::string(e)] = b;
        }

        if (glslang_compatibility_) {
            for (std::size_t i = 0; i < PpGlslangExtensionCount(); ++i) {
                behaviors_[std::string(PpGlslangExtensionName(i))] = b;
            }
        }

        return;
    }

    if (!supported_.count(ext) && !(glslang_compatibility_ && PpGlslangExtensionSupported(ext))) {
        if (b == Text::kRequire && !preprocess_only_) {
            PpError(
                loc,
                Text::kExtensionIsNotSupported,
                Text::kDirectiveExtension,
                Text::kStringFormat,
                ext);
        } else {
            PpWarn(
                loc,
                Text::kExtensionIsNotSupported,
                Text::kDirectiveExtension,
                Text::kStringFormat,
                ext);
        }

        return;
    }
    behaviors_[ext] = b;

    if (glslang_compatibility_) {
        PpPropagateCompatibilityExtensions(*this, line, ext, behavior);
    }
}

/**
 * @brief Preserves collected pragma tokens in the emitted source.
 *
 * @param loc Source location used for emitted text or diagnostics; borrowed for the call.
 * @param tokens Collected pragma tokens, borrowed while the directive is emitted.
 */
void TParseContextBase::HandlePragma(const TSourceLoc& loc, const TVector<TString>& tokens) {
    if (output_state_) {
        output_state_->Pragma(loc.line_, tokens);
        return;
    }

    if (tokens.empty()) {
        return;
    }
    AlignOutput(loc.line_, loc.string_);
    std::string text  = Text::kDirectivePragma;
    bool        first = true;
    for (const auto& token : tokens) {
        if (!glslang_compatibility_ || first) {
            text += ' ';
        }
        text += token.c_str();
        first = false;
    }
    Directive(text);
}

/**
 * @brief Preserves an active error directive only in reference-compatible partial output.
 * @param line Directive line.
 * @param message Collected error-directive body; diagnostics are emitted separately.
 */
void TParseContextBase::NotifyErrorDirective(int line, const char* message) {
    if (output_state_) {
        output_state_->Error(line, message);
    }
}
}

namespace XOS::TSCC::PP {

/**
 * @brief Diagnoses reserved macro names while allowing the trusted built-in preamble.
 *
 * @param loc Source location used for emitted text or diagnostics; borrowed for the call.
 * @param identifier Borrowed NUL-terminated macro name to check for reserved spellings.
 * @param op Borrowed NUL-terminated directive or operation label included in reserved-name
 * diagnostics.
 */
void TParseContextBase::ReservedPpErrorCheck(
    const TSourceLoc& loc,
    const char*       identifier,
    const char*       op) {
    if (loc.string_ < 0) {
        return;
    }

    if (strncmp(identifier, Extension::kReservedPrefix, 3) == 0 &&
        !ExtensionTurnedOn(E_GL_EXT_spirv_intrinsics)) {
        PpError(loc, Text::kNamesBeginningWithGlCanTBeUn, op, identifier);
    } else if (strncmp(identifier, Text::kDefined, 8) == 0) {
        if (RelaxedErrors()) {
            PpWarn(loc, Text::kDefinedIsUnDefined, op, identifier);
        } else {
            PpError(loc, Text::kDefinedCanTBeUnDefined, op, identifier);
        }
    } else if (
        strstr(identifier, Text::kDoubleUnderscore) != nullptr &&
        !ExtensionTurnedOn(E_GL_EXT_spirv_intrinsics)) {
        if (IsEsProfile() && (strcmp(identifier, Text::kBuiltinLine) == 0 ||
                              strcmp(identifier, Text::kBuiltinFile) == 0 ||
                              strcmp(identifier, Text::kBuiltinVersion) == 0)) {
            PpError(loc, Text::kPredefinedNamesCanTBeUnDefined, op, identifier);
        } else {
            if (IsEsProfile() && version_ < 300 && !RelaxedErrors() &&
                (preprocess_only_ || glslang_compatibility_)) {
                PpError(
                    loc,
                    Text::kNamesContainingConsecutiveUnderscoresAreReservedAndAn,
                    op,
                    identifier);
            } else {
                PpWarn(
                    loc, Text::kNamesContainingConsecutiveUnderscoresAreReserved, op, identifier);
            }
        }
    }
}

/**
 * @brief Reports whether the selected language version permits a line continuation.
 *
 * @param loc Source location used for emitted text or diagnostics; borrowed for the call.
 * @param endOfComment Whether this continuation occurs at the end of a line comment.
 * @return Whether the current language permits the continuation. End-of-comment cases may
 * additionally emit a warning.
 */
bool TParseContextBase::LineContinuationCheck(const TSourceLoc& loc, bool endOfComment) {
    const char* message = Text::kLineContinuation;

    if (disable_line_continuations_) {
        return false;
    }

    if (mesa_compatibility_ || (endOfComment && allow_comment_continuations_)) {
        return true;
    }

    bool lineContinuationAllowed =
        (IsEsProfile() && version_ >= 300) ||
        (!IsEsProfile() &&
         (version_ >= 420 || ExtensionTurnedOn(E_GL_ARB_shading_language_420pack)));

    if (endOfComment) {
        if (lineContinuationAllowed) {
            PpWarn(loc, Text::kUsedAtEndOfCommentTheFollowingLine, message, Text::kEmpty);
        } else {
            PpWarn(loc, Text::kUsedAtEndOfCommentButThisVersion, message, Text::kEmpty);
        }

        return lineContinuationAllowed;
    }

    if (RelaxedErrors()) {
        if (!lineContinuationAllowed) {
            PpWarn(loc, Text::kNotAllowedInThisVersion, message, Text::kEmpty);
        }

        return true;
    } else {
        ProfileRequires(loc, E_ES_PROFILE, 300, nullptr, message);
        ProfileRequires(loc, ~E_ES_PROFILE, 420, E_GL_ARB_shading_language_420pack, message);
    }

    return lineContinuationAllowed;
}

}
