/**
 * @file pp-preprocess.cc
 * @brief Request setup, language selection, newline normalization and C API ownership.
 */

#include "pp-extensions.h"
#include "pp-strings.h"

#include "pp-preprocess.h"

#include <cctype>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <new>
#include <string_view>
#include <climits>
#include <vector>

#include "pp-internal.h"
#include "pp-parse-context.h"
#include "pp-compatibility-policy.h"
#include "pp-output-state.h"
#include "pp-process.h"

namespace {
using namespace XOS::TSCC::PP;

/**
 * @brief Returns the current thread's reusable temporary preprocessing pool.
 * @return Thread-owned pool; request scopes and nested calls reclaim their own allocations.
 */
TPoolAllocator& GetPreprocessingPool() {
    thread_local TPoolAllocator pool;
    return pool;
}

/**
 * @brief Installs a request-local thread pool and restores the previous pool on exit.
 */
struct PoolScope {
    /**
     * @brief Previously active thread pool, restored when this request scope ends.
     */
    TPoolAllocator* previous_ = nullptr;

    /**
     * @brief Pool whose nested scope serves this request; at most 1 MiB is cached.
     */
    TPoolAllocator& pool_;

    /**
     * @brief Pushes a fresh allocation scope while saving the previous active pool.
     * @param pool Instance or C entry point allocator serving this request.
     */
    explicit PoolScope(TPoolAllocator& pool) : pool_(pool) {
        pool_.Push();
        previous_ = SetThreadPoolAllocator(&pool_);
    }

    /**
     * @brief Reclaims request allocations, trims cached pages and restores the previous active
     * pool.
     */
    ~PoolScope() {
        pool_.Pop();
        pool_.ReleaseUnusedPages(128);
        SetThreadPoolAllocator(previous_);
    }
};

/**
 * @brief Creates a malloc-owned NUL-terminated copy of a string.
 *
 * @param text Source or output text borrowed for the duration of the operation.
 * @return New malloc-owned string, or null on allocation failure; the caller must free it.
 */
char* Copy(const std::string& text) {
    char* result = static_cast<char*>(std::malloc(text.size() + 1));
    if (result) {
        std::memcpy(result, text.c_str(), text.size() + 1);
    }

    return result;
}

/**
 * @brief Checks whether a language version and profile form a supported pair.
 *
 * @param version Numeric GLSL language version such as 100, 300 or 460.
 * @param profile GLSL language profile used for version and feature checks.
 * @return True when the numeric version is supported by the selected profile.
 */
bool ValidVersion(int version, EProfile profile) {
    if (profile == E_ES_PROFILE) {
        return version == 100 || version == 300 || version == 310 || version == 320;
    }
    switch (version) {
    case 110:
    case 120:
    case 130:
    case 140:
    case 150:
    case 330:
    case 400:
    case 410:
    case 420:
    case 430:
    case 440:
    case 450:
    case 460: return true;
    default:  return false;
    }
}

/**
 * @brief Checks whether text is a non-empty ASCII-style preprocessing identifier.
 *
 * @param name Borrowed NUL-terminated spelling used by this operation.
 * @return True for a non-null, non-empty identifier spelling; false otherwise.
 */
bool Identifier(const char* name) {
    if (!name || !(std::isalpha(static_cast<unsigned char>(*name)) || *name == '_')) {
        return false;
    }
    for (++name; *name; ++name) {
        if (!(std::isalnum(static_cast<unsigned char>(*name)) || *name == '_')) {
            return false;
        }
    }

    return true;
}

/**
 * @brief Rejects host replacement text that could escape its injected definition line.
 * @param text Non-null NUL-terminated replacement text; no physical newline is allowed.
 * @return True for balanced strings/comments and no unquoted backslash; false for invalid text.
 */
bool ValidDefineValue(const char* text) {
    if (std::strpbrk(text, XOS::TSCC::PP::Text::kLineBreaks)) {
        return false;
    }
    std::size_t last = std::strlen(text);
    while (last && std::isspace(static_cast<unsigned char>(text[last - 1]))) {
        --last;
    }

    if (last && text[last - 1] == '\\') {
        return false;
    }
    bool quoted  = false;
    bool comment = false;
    for (std::size_t i = 0; text[i]; ++i) {
        const char ch = text[i];
        if (comment) {
            if (ch == '*' && text[i + 1] == '/') {
                comment = false;
                ++i;
            }
        } else if (quoted) {
            if (ch == '\\') {
                if (!text[++i]) {
                    return false;
                }
            } else if (ch == '"') {
                quoted = false;
            }
        } else if (ch == '/' && text[i + 1] == '/') {
            return true;
        } else if (ch == '/' && text[i + 1] == '*') {
            comment = true;
            ++i;
        } else if (ch == '"') {
            quoted = true;
        } else if (ch == '\\') {
            return false;
        }
    }

    return !quoted && !comment;
}

/**
 * @brief Checks the canonical first physical line required for a modern ES version directive.
 * @param line Borrowed normalized first line, without its newline.
 * @return True for horizontal whitespace, #version, a modern ES version and the es profile only.
 */
bool ValidEsVersionLine(std::string_view line) {
    const auto whitespace = [&line]() {
        while (!line.empty() && (line.front() == ' ' || line.front() == '\t')) {
            line.remove_prefix(1);
        }
    };
    whitespace();
    if (line.empty() || line.front() != '#') {
        return false;
    }
    line.remove_prefix(1);
    whitespace();
    if (line.substr(0, 7) != XOS::TSCC::PP::Text::kVersion) {
        return false;
    }
    line.remove_prefix(7);
    if (line.empty() || (line.front() != ' ' && line.front() != '\t')) {
        return false;
    }
    whitespace();
    if (line.substr(0, 3) != XOS::TSCC::PP::Text::kVersion300 &&
        line.substr(0, 3) != XOS::TSCC::PP::Text::kVersion310 &&
        line.substr(0, 3) != XOS::TSCC::PP::Text::kVersion320) {
        return false;
    }
    line.remove_prefix(3);
    if (line.empty() || (line.front() != ' ' && line.front() != '\t')) {
        return false;
    }
    whitespace();
    if (line.substr(0, 2) != XOS::TSCC::PP::Text::kEs) {
        return false;
    }
    line.remove_prefix(2);
    whitespace();
    return line.empty();
}

/**
 * @brief Runs one preprocessing request with an isolated allocator scope.
 *
 * Preserves original newline bytes in glslang mode, otherwise normalizes LF, CRLF, CR and LFCR.
 * Injects built-in macros and appends expanded tokens to the request output.
 *
 * @param storage Allocator owning the request pages.
 * @param sources Borrowed source strings whose concatenation forms the shader.
 * @param source_count Number of source strings, including an empty source when no input is given.
 * @param options Optional borrowed options; null selects desktop GLSL 110 defaults. An explicit
 * version directive overrides the fallback mode.
 * @param result Non-null output record. Destroy any earlier contents before reuse; returned strings
 * belong to the caller and must be released with tscc_preprocess_result_destroy.
 * @param output Empty reusable source destination, or null for a C-owned source copy.
 * @return 0 on success, 1 when preprocessing records errors, or -1 when options or result
 * allocation fail.
 */
int Process(
    TPoolAllocator&              storage,
    const std::string_view*      sources,
    size_t                       source_count,
    const TSCCPreprocessOptions* options,
    TSCCPreprocessResult*        result,
    std::string*                 output) {
    PoolScope pool(storage);

    /*
     * Slot zero holds the built-in preamble. Borrow a single terminated source when its
     * bytes are already suitable for the selected scanner.
     */
    const bool           preserve_newlines = options != nullptr && options->glslang_compatibility_;
    const bool           parser_output     = options != nullptr && options->separate_pragma_tokens_;
    TVector<const char*> strings(source_count + 1);
    TVector<size_t>      lengths(source_count + 1);
    TVector<TString>     normalized;

    const auto first_source = sources[0];
    const bool borrow_source =
        source_count == 1 && !first_source.empty() &&
        (first_source.back() == '\n' ||
         (preserve_newlines && !parser_output && first_source.back() == '\r')) &&
        (preserve_newlines || first_source.find('\r') == std::string_view::npos);
    bool   hasPhysicalNewline     = borrow_source;
    size_t totalLength            = 0;
    int    syntheticNewlineSource = -1;
    size_t syntheticNewlineLine   = 0;
    if (borrow_source) {
        strings[1] = first_source.data();
        lengths[1] = totalLength = first_source.size();
    } else {
        /*
         * Preserve source-string boundaries, including a newline pair split across two strings.
         */
        normalized.resize(source_count);
        bool pendingPair  = false;
        char firstNewline = 0;
        for (size_t part = 0; part < source_count; ++part) {
            if (preserve_newlines) {
                const auto source = sources[part];
                if (!source.empty()) {
                    normalized[part].assign(source.data(), source.size());
                }
                totalLength += source.size();
                hasPhysicalNewline =
                    hasPhysicalNewline || source.find_first_of(XOS::TSCC::PP::Text::kLineBreaks) !=
                                              std::string_view::npos;
                continue;
            }
            normalized[part].reserve(sources[part].size() + 1);
            for (char ch : sources[part]) {
                if (pendingPair) {
                    pendingPair = false;
                    if ((ch == '\r' || ch == '\n') && ch != firstNewline) {
                        continue;
                    }
                }

                if (ch == '\r' || ch == '\n') {
                    hasPhysicalNewline = true;
                    normalized[part] += '\n';
                    pendingPair  = true;
                    firstNewline = ch;
                } else {
                    normalized[part] += ch;
                }
            }
            totalLength += normalized[part].size();
        }
        if (totalLength != 0) {
            size_t last = normalized.size() - 1;
            while (last > 0 && normalized[last].empty()) {
                --last;
            }
            const auto last_byte = normalized[last].back();
            if (last_byte != '\n' && !(preserve_newlines && !parser_output && last_byte == '\r')) {
                syntheticNewlineSource = static_cast<int>(last);
                syntheticNewlineLine =
                    std::count(normalized[last].begin(), normalized[last].end(), '\n') + 1;
                normalized[last] += '\n';
                ++totalLength;
            }
        }
        for (size_t i = 0; i < normalized.size(); ++i) {
            strings[i + 1] = normalized[i].c_str();
            lengths[i + 1] = normalized[i].size();
        }
    }
    int      version          = 0;
    EProfile profile          = E_NO_PROFILE;
    bool     notFirstToken    = true;
    bool     misplacedVersion = true;

    /*
     * Without a physical '#' byte, the version probe always reports an absent directive.
     */
    for (size_t source = 1; source <= source_count; ++source) {
        if (lengths[source] != 0 && std::memchr(strings[source], '#', lengths[source]) != nullptr) {
            TInputScanner scan(
                static_cast<int>(source_count), strings.data() + 1, lengths.data() + 1);
            misplacedVersion = scan.ScanVersion(version, profile, notFirstToken);
            break;
        }
    }

    /**
     * @brief Source directives choose the language mode before fallback options and built-ins.
     */
    EProfile declaredProfile = profile;
    bool     explicitVersion = version != 0;
    if (!explicitVersion) {
        version = options && options->default_version_ ? options->default_version_
                  : options && options->gles_          ? 100
                                                       : 110;
        profile = options && options->gles_ ? E_ES_PROFILE
                  : version >= 150          ? E_CORE_PROFILE
                                            : E_NO_PROFILE;
    } else if (version == 100) {
        profile = E_ES_PROFILE;
    } else if (profile == E_NO_PROFILE && version >= 150) {
        profile = E_CORE_PROFILE;
    }

    if (!explicitVersion && options && options->glslang_compatibility_ && version == 100) {
        profile = E_ES_PROFILE;
    }
    std::string       local_output;
    TParseContextBase context(version, profile, output != nullptr ? *output : local_output);
    context.synthetic_newline_source_ = syntheticNewlineSource;
    context.synthetic_newline_line_   = syntheticNewlineLine;
    context.output_.reserve(std::min(totalLength, size_t(65536)));
    if (options) {
        context.disable_includes_            = options->disable_includes_;
        context.preprocess_only_             = options->preprocess_only_;
        context.mesa_compatibility_          = options->mesa_compatibility_;
        context.glslang_compatibility_       = options->glslang_compatibility_;
        context.stage_                       = options->stage_;
        context.disable_line_continuations_  = options->disable_line_continuations_;
        context.allow_comment_continuations_ = options->allow_comment_continuations_;
        context.reject_macro_defined_        = options->reject_macro_defined_;
    }
    TSourceLoc initial;
    initial.Init();
    initial.line_     = 1;
    const auto target = options ? options->target_ : TSCC_TARGET_SOURCE;
    if (context.stage_ < 0 || context.stage_ > 13 || target < TSCC_TARGET_SOURCE ||
        target > TSCC_TARGET_VULKAN_1_4) {
        return -1;
    }

    const bool vulkan = target >= TSCC_TARGET_VULKAN_1_0;
    if (target != TSCC_TARGET_SOURCE) {
        constexpr int spirv_minor_versions[] = {-1, 0, 0, 3, 5, 6, 6};
        context.spirv_minor_version_         = spirv_minor_versions[target];
        const int minimum                    = profile == E_ES_PROFILE ? 310 : vulkan ? 140 : 330;
        if (profile == E_COMPATIBILITY_PROFILE && context.glslang_compatibility_) {
            /*
             * The reference emits a profile diagnostic and still builds a source AST.
             */
            context.PpWarn(
                initial,
                XOS::TSCC::PP::Text::kSpirVGenerationDoesNotSupportTheCompatibility,
                XOS::TSCC::PP::Text::kDirectiveVersion,
                XOS::TSCC::PP::Text::kEmpty);
        } else if (version < minimum || profile == E_COMPATIBILITY_PROFILE) {
            context.PpError(
                initial,
                XOS::TSCC::PP::Text::kLanguageVersionOrProfileDoesNotSupportThis,
                XOS::TSCC::PP::Text::kDirectiveVersion,
                XOS::TSCC::PP::Text::kEmpty);
        }
    }

    if (context.glslang_compatibility_) {
        const bool es      = profile == E_ES_PROFILE;
        const int  minimum = context.stage_ >= 12                         ? (es ? 320 : 450)
                             : context.stage_ == 5                        ? (es ? 310 : 420)
                             : context.stage_ >= 2 && context.stage_ <= 4 ? (es ? 310 : 150)
                                                                          : 0;
        if (version < minimum ||
            (context.stage_ >= 6 && context.stage_ <= 11 && (es || version < 460))) {
            context.PpError(
                initial,
                XOS::TSCC::PP::Text::kLanguageVersionDoesNotSupportThisShaderStage,
                XOS::TSCC::PP::Text::kDirectiveVersion,
                XOS::TSCC::PP::Text::kEmpty);
        }
    }

    if (!context.preprocess_only_ && !context.mesa_compatibility_ && profile == E_ES_PROFILE &&
        version >= 300 && explicitVersion) {
        TString firstLine;
        for (size_t i = 1; i < strings.size(); ++i) {
            const std::string_view part(strings[i], lengths[i]);
            const auto             newline = part.find_first_of(XOS::TSCC::PP::Text::kLineBreaks);
            firstLine.append(
                part.data(), newline == std::string_view::npos ? part.size() : newline);
            if (newline != std::string_view::npos) {
                break;
            }
        }

        if (!hasPhysicalNewline) {
            context.PpError(
                initial,
                XOS::TSCC::PP::Text::kEsVersionDeclarationRequiresAPhysicalNewline,
                XOS::TSCC::PP::Text::kDirectiveVersion,
                XOS::TSCC::PP::Text::kEmpty);
        }

        if (!ValidEsVersionLine(std::string_view(firstLine.data(), firstLine.size()))) {
            context.PpError(
                initial,
                XOS::TSCC::PP::Text::kEsVersionMustBeDeclaredOnTheFirst,
                XOS::TSCC::PP::Text::kDirectiveVersion,
                XOS::TSCC::PP::Text::kEmpty);
        }
    }

    if (!context.preprocess_only_ && !context.mesa_compatibility_ &&
        !ValidVersion(version, profile)) {
        context.PpError(
            initial,
            XOS::TSCC::PP::Text::kUnsupportedGlslVersionProfile,
            XOS::TSCC::PP::Text::kDirectiveVersion,
            XOS::TSCC::PP::Text::kEmpty);
    }

    if (explicitVersion && version < 150 && declaredProfile != E_NO_PROFILE) {
        context.PpError(
            initial,
            XOS::TSCC::PP::Text::kProfileRequiresVersion150OrNewer,
            XOS::TSCC::PP::Text::kDirectiveVersion,
            XOS::TSCC::PP::Text::kEmpty);
    }

    if (explicitVersion && notFirstToken) {
        context.PpError(
            initial,
            XOS::TSCC::PP::Text::kMustOccurFirstInShader,
            XOS::TSCC::PP::Text::kDirectiveVersion,
            XOS::TSCC::PP::Text::kEmpty);
    }

    /**
     * @brief The reference records invalid setup modes, then scans with its corrected mode.
     * Preserve the declared spelling in callbacks while using the corrected feature rules.
     */
    if (context.glslang_compatibility_) {
        if (version == 100 || version == 300 || version == 310 || version == 320) {
            profile = E_ES_PROFILE;
        } else if (version < 150) {
            profile = E_NO_PROFILE;
        } else if (profile == E_ES_PROFILE) {
            profile = E_CORE_PROFILE;
        }

        if (!ValidVersion(version, profile)) {
            version = profile == E_ES_PROFILE ? 310 : 450;
            profile = profile == E_ES_PROFILE ? E_ES_PROFILE : E_CORE_PROFILE;
        }

        const bool es = profile == E_ES_PROFILE;

        if (context.stage_ >= 2 && context.stage_ <= 4 && version < (es ? 310 : 150)) {
            version = es ? 310 : context.stage_ == 2 ? 150 : 400;
            profile = E_CORE_PROFILE;
        } else if (context.stage_ == 5 && version < (es ? 310 : 420)) {
            version = es ? 310 : 420;
        } else if (context.stage_ >= 6 && context.stage_ <= 11 && (es || version < 460)) {
            version = 460;
        } else if (context.stage_ >= 12 && version < (es ? 320 : 450)) {
            version = es ? 320 : 450;
        }

        context.version_ = version;
        context.profile_ = profile;
    }

    /**
     * @brief Built-in definitions occupy a separate negative-numbered logical source string.
     */
    TString preamble;
    preamble.reserve(192);
    if (profile == E_ES_PROFILE) {
        preamble += XOS::TSCC::PP::Text::kDefineGlEs;
    }

    if (profile != E_ES_PROFILE && version >= 150) {
        preamble += XOS::TSCC::PP::Text::kDefineGlCoreProfile;
    }

    if (profile == E_COMPATIBILITY_PROFILE) {
        preamble += XOS::TSCC::PP::Text::kDefineGlCompatibilityProfile;
    }

    if (profile == E_ES_PROFILE || version >= 130) {
        preamble += XOS::TSCC::PP::Text::kDefineGlFragmentPrecisionHigh;
    }
    context.supported_.insert(E_GL_GOOGLE_include_directive);
    context.supported_.insert(E_GL_GOOGLE_cpp_style_line_directive);
    preamble += XOS::TSCC::PP::Text::kDefineGlGoogleIncludeDirective;
    preamble += XOS::TSCC::PP::Text::kDefineGlGoogleCppStyleLineDirective;
    const bool defer_extension_macros =
        context.glslang_compatibility_ &&
        (!options || (options->extension_count_ == 0 && options->define_count_ == 0));
    if (context.glslang_compatibility_ && !defer_extension_macros) {
        PpAppendGlslangPredefines(preamble, version, profile == E_ES_PROFILE);
    }
    if (target == TSCC_TARGET_OPENGL_SPIRV) {
        preamble += XOS::TSCC::PP::Text::kDefineGlSpirv;
    } else if (vulkan) {
        preamble += XOS::TSCC::PP::Text::kDefineVulkan;
    }

    if (options) {
        for (size_t i = 0; i < options->extension_count_; ++i) {
            const char* name = options->extensions_[i];
            if (!Identifier(name) ||
                std::strncmp(name, XOS::TSCC::PP::Extension::kReservedPrefix, 3) != 0) {
                return -1;
            }

            if (context.supported_.insert(name).second) {
                preamble += XOS::TSCC::PP::Text::kDefinePrefix;
                preamble += name;
                preamble += XOS::TSCC::PP::Text::kEnabledSuffix;
            }
        }
    }

    if (options) {
        for (size_t i = 0; i < options->define_count_; ++i) {
            const auto& define = options->defines_[i];
            const char* value  = define.value_ ? define.value_ : XOS::TSCC::PP::Text::kOne;
            if (!Identifier(define.name_) || !ValidDefineValue(value)) {
                return -1;
            }

            const std::string name(define.name_);
            if (name == XOS::TSCC::PP::Text::kBuiltinLine ||
                name == XOS::TSCC::PP::Text::kBuiltinFile ||
                name == XOS::TSCC::PP::Text::kBuiltinVersion ||
                name == XOS::TSCC::PP::Extension::kEs ||
                name == XOS::TSCC::PP::Extension::kCoreProfile ||
                name == XOS::TSCC::PP::Extension::kCompatibilityProfile ||
                name == XOS::TSCC::PP::Extension::kFragmentPrecisionHigh ||
                context.supported_.count(name) ||
                !context.external_defines_.insert(define.name_).second) {
                return -1;
            }

            if (!define.allow_override_) {
                context.protected_defines_.insert(define.name_);
            }
            preamble += XOS::TSCC::PP::Text::kDefinePrefix;
            preamble += define.name_;
            preamble += ' ';
            preamble += value;
            preamble += '\n';
        }
    }

    preamble += '\n';
    strings[0] = preamble.c_str();
    lengths[0] = preamble.size();
    TInputScanner scanner(
        static_cast<int>(strings.size()), strings.data(), lengths.data(), nullptr, 1);
    const bool    escape_strings = options != nullptr && options->escape_output_strings_;
    PPOutputState compatible_output(scanner, context.output_, escape_strings, parser_output);
    context.output_state_ = context.glslang_compatibility_ ? &compatible_output : nullptr;
    context.SetScanner(&scanner);
    const bool initialization_failed =
        context.glslang_compatibility_ && profile == E_NO_PROFILE && version >= 150;

    if (initialization_failed) {
        scanner.SetEndOfInput();
    }

    TShader::Includer includer(options);
    TPPContext        pp(
        context,
        options && options->source_name_ ? options->source_name_ : XOS::TSCC::PP::Text::kEmpty,
        includer);
    const bool version_error =
        context.glslang_compatibility_
            ? !explicitVersion || notFirstToken ||
                  (profile == E_ES_PROFILE && version >= 300 && misplacedVersion)
            : explicitVersion && misplacedVersion && notFirstToken;
    pp.SetInput(scanner, version_error, defer_extension_macros);
    TPpToken token;
    for (;;) {
        const int kind = pp.Tokenize(token);
        if (kind == EndOfInput) {
            break;
        }

        if (context.output_state_) {
            context.output_state_->Token(kind, token);
            continue;
        }

        context.AppendToken(
            token.loc_, kind == PP_ATOM_CONST_STRING ? XOS::TSCC::PP::Text::kQuote : token.name_);

        if (kind == PP_ATOM_CONST_STRING) {
            PpAppendStringPayload(context.output_, token.name_, escape_strings);
            context.output_ += '"';
        }
    }

    if ((!initialization_failed && context.glslang_compatibility_) ||
        (!context.output_.empty() && context.output_.back() != '\n')) {
        context.output_ += '\n';
    }

    /*
     * The C facade transfers malloc-owned copies. The C++ facade already owns the output buffer.
     */
    const bool copy_source      = output == nullptr;
    const bool copy_diagnostics = copy_source || !context.diagnostics_.empty();
    if (copy_source) {
        result->source_ = Copy(context.output_);
    }
    if (copy_diagnostics) {
        result->diagnostics_ = Copy(context.diagnostics_);
    }
    if ((copy_source && !result->source_) || (copy_diagnostics && !result->diagnostics_)) {
        tscc_preprocess_result_destroy(result);
        return -1;
    }

    if (!context.extension_directives_.empty()) {
        result->extensions_ = static_cast<TSCCPreprocessExtension*>(
            std::calloc(context.extension_directives_.size(), sizeof(TSCCPreprocessExtension)));
        if (!result->extensions_) {
            tscc_preprocess_result_destroy(result);
            return -1;
        }
        for (const auto& directive : context.extension_directives_) {
            auto& entry     = result->extensions_[result->extension_count_++];
            entry.name_     = Copy(directive.name_);
            entry.behavior_ = Copy(directive.behavior_);
            entry.source_   = Copy(directive.source_);
            entry.line_     = directive.line_;
            if (!entry.name_ || !entry.behavior_ || !entry.source_) {
                tscc_preprocess_result_destroy(result);
                return -1;
            }
        }
    }

    return context.errors_ ? 1 : 0;
}
}

/**
 * @brief Preprocesses a NUL-terminated GLSL or GLSL ES source string.
 *
 * The source and options are borrowed only during this call. Result strings are independently
 * allocated even when preprocessing returns 1. On -1 they may be null. Destroy the result after
 * either success or failure. Requests use isolated thread-local pools and may run concurrently.
 *
 * @param source Non-null NUL-terminated shader source, borrowed for the duration of the call.
 * @param options Optional borrowed options; null selects desktop GLSL 110 defaults. An explicit
 * version directive overrides the fallback mode.
 * @param result Non-null output record. Destroy any earlier contents before reuse; returned strings
 * belong to the caller and must be released with tscc_preprocess_result_destroy.
 * @return 0 on success, 1 on a preprocessing error, or -1 for invalid arguments or allocation
 * failure.
 */
extern "C" int tscc_preprocess(
    const char*                  source,
    const TSCCPreprocessOptions* options,
    TSCCPreprocessResult*        result) {
    return tscc_preprocess_sources(1, &source, nullptr, options, result);
}

/**
 * @brief Preprocesses concatenated source strings while retaining physical source indices.
 * @param count Number of source strings; zero represents empty source.
 * @param sources Borrowed array of count non-null source pointers, or null when count is zero.
 * @param lengths Optional byte lengths; null uses NUL termination. Explicit buffers must not
 * contain NUL bytes.
 * @param options Optional borrowed language and extension settings.
 * @param result Non-null output record; destroy previous contents before reuse.
 * @return 0 on success, 1 on preprocessing errors, or -1 for invalid arguments or allocation
 * failure.
 */
extern "C" int tscc_preprocess_sources(
    size_t                       count,
    const char* const*           sources,
    const size_t*                lengths,
    const TSCCPreprocessOptions* options,
    TSCCPreprocessResult*        result) {
    try {
        return XOS::TSCC::PP::PpProcessSources(
            GetPreprocessingPool(), count, sources, lengths, options, result);
    } catch (const std::bad_alloc&) {
        if (result != nullptr) {
            *result = {};
        }
        return -1;
    }
}

/**
 * @brief Checks API arguments and preprocesses with the supplied pool.
 * @param pool Allocator that retains pages between requests.
 * @param count Number of borrowed source buffers.
 * @param sources Source buffer addresses or null for an empty array.
 * @param lengths Corresponding byte lengths, or null for NUL-terminated input.
 * @param options Optional language and preprocessor settings.
 * @param result Destination for result ownership.
 * @param output Optional empty request storage owned by the C++ facade.
 * @return tscc_preprocess_sources status code.
 */
int XOS::TSCC::PP::PpProcessSources(
    TPoolAllocator&              pool,
    size_t                       count,
    const char* const*           sources,
    const size_t*                lengths,
    const TSCCPreprocessOptions* options,
    TSCCPreprocessResult*        result,
    std::string*                 output) {
    if (!result) {
        return -1;
    }
    result->source_          = nullptr;
    result->diagnostics_     = nullptr;
    result->extensions_      = nullptr;
    result->extension_count_ = 0;
    if ((count && !sources) || count >= static_cast<size_t>(INT_MAX) ||
        (options && options->extension_count_ && !options->extensions_) ||
        (options && options->define_count_ && !options->defines_) ||
        (options && options->include_directory_count_ && !options->include_directories_)) {
        return -1;
    }

    if (options) {
        for (size_t i = 0; i < options->include_directory_count_; ++i) {
            if (!options->include_directories_[i]) {
                return -1;
            }
        }
    }
    try {
        std::string_view              one_source;
        std::vector<std::string_view> fragments;
        auto*                         input = &one_source;
        if (count > 1) {
            fragments.resize(count);
            input = fragments.data();
        }
        for (size_t i = 0; i < count; ++i) {
            if (!sources[i]) {
                return -1;
            }

            const size_t length = lengths ? lengths[i] : std::strlen(sources[i]);
            if (lengths && std::memchr(sources[i], 0, length)) {
                return -1;
            }
            input[i] = std::string_view(sources[i], length);
        }

        return Process(pool, input, count == 0 ? 1 : count, options, result, output);
    } catch (const std::bad_alloc&) {
        tscc_preprocess_result_destroy(result);
        return -1;
    }
}

/**
 * @brief Releases result-owned strings and resets both result pointers.
 *
 * Only pass records initialized by tscc_preprocess or with both pointers initialized to null.
 * Borrowed source and option buffers are never freed.
 *
 * @param result Result whose owned strings are freed and reset to null; null is accepted and
 * already-reset records are safe to destroy again.
 */
extern "C" void tscc_preprocess_result_destroy(TSCCPreprocessResult* result) {
    if (!result) {
        return;
    }
    for (size_t i = 0; i < result->extension_count_; ++i) {
        std::free(result->extensions_[i].name_);
        std::free(result->extensions_[i].behavior_);
        std::free(result->extensions_[i].source_);
    }
    std::free(result->extensions_);
    std::free(result->source_);
    std::free(result->diagnostics_);
    result->source_          = nullptr;
    result->diagnostics_     = nullptr;
    result->extensions_      = nullptr;
    result->extension_count_ = 0;
}
