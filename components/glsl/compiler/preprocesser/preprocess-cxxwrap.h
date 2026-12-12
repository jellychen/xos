/**
 * @file preprocess-cxxwrap.h
 * @brief Declares an owning C++17 facade without exposing C or implementation headers.
 */

#ifndef GLSL_PREPROCESS_CXXWRAP_H
#define GLSL_PREPROCESS_CXXWRAP_H

#include <cstddef>
#include <memory>
#include <string_view>
#include <vector>
#include "../common/glsl-target.h"
#include "pp-extension-directive.h"
#include "pp-shader-stage.h"

namespace GLSL {

/**
 * @brief Owns preprocessing settings, output and diagnostics behind an opaque implementation.
 *
 * Input views are borrowed only during Process or ProcessSources. Returned views remain valid
 * until the next processing call or destruction of their owning implementation. Settings changes
 * preserve the previous result. Separate instances may run concurrently; synchronize access to
 * the same instance. Moving transfers settings and results; the moved-from instance is reusable.
 * C++ allocation exceptions propagate to the caller without replacing an existing result.
 */
class Preprocessor final {
public:

    /**
     * @brief Distinguishes an unused object, successful output and the C interface error codes.
     */
    enum class Status {
        /**
         * @brief No request has completed for this instance.
         */
        NOT_RUN = -2,

        /**
         * @brief The C interface rejected arguments or could not allocate its result.
         */
        INVALID_ARGUMENT_OR_ALLOCATION_FAILURE = -1,

        /**
         * @brief Preprocessing completed successfully; warnings may still be present.
         */
        SUCCESS = 0,

        /**
         * @brief Source was rejected with preprocessing diagnostics and possible partial output.
         */
        PREPROCESS_ERROR = 1
    };

    /**
     * @brief Creates a desktop GLSL 110 preprocessor with strict default settings.
     */
    Preprocessor();

    /**
     * @brief Releases owned settings, output and diagnostics, invalidating their views.
     */
    ~Preprocessor();

    /**
     * @brief Disallows copying an owner of result views.
     * @param other Instance that cannot be copied.
     */
    Preprocessor(const Preprocessor& other) = delete;

    /**
     * @brief Disallows copy assignment of an owner of result views.
     * @param other Instance that cannot be copied.
     * @return No result; this operation is deleted.
     */
    Preprocessor& operator=(const Preprocessor& other) = delete;

    /**
     * @brief Transfers settings and results without relocating their owned buffers.
     * @param other Instance left empty, with NOT_RUN status and default settings on reuse.
     */
    Preprocessor(Preprocessor&& other) noexcept;

    /**
     * @brief Releases this object's results and transfers another instance's implementation.
     * @param other Instance left empty and reusable; self-assignment preserves this instance.
     * @return This instance after ownership transfer.
     */
    Preprocessor& operator=(Preprocessor&& other) noexcept;

    /**
     * @brief Selects ES 100 rather than desktop 110 as the fallback language mode.
     * @param enabled Whether to select ES; an explicit version directive takes priority.
     * @return This instance for chained configuration.
     */
    Preprocessor& SetGles(bool enabled = true);

    /**
     * @brief Overrides the fallback language version when no version directive is present.
     * @param version Supported version number, or zero to use the selected mode's default.
     * @return This instance for chained configuration; invalid versions are rejected on processing.
     */
    Preprocessor& SetDefaultVersion(int version);

    /**
     * @brief Copies an extension name into the supported-extension list.
     * @param name GL_-prefixed identifier; invalid names are rejected on processing, including NUL.
     * @return This instance for chained configuration; the input view may expire after this call.
     */
    Preprocessor& AddExtension(std::string_view name);

    /**
     * @brief Removes configured extension support without changing the previous output.
     * @return This instance for chained configuration.
     */
    Preprocessor& ClearExtensions();

    /**
     * @brief Copies or replaces one external macro in the owned definition set.
     * @param name Borrowed macro identifier, copied before returning; duplicate names update the
     * set.
     * @param value Borrowed replacement text, copied before returning; defaults to 1, or may be
     * empty.
     * @param allowOverride Whether source can replace or undefine this macro. False rejects either
     * operation with a preprocessing error, even for an identical replacement.
     * @return This instance for chained configuration. Invalid definitions are rejected by Process.
     */
    Preprocessor&
    AddDefine(std::string_view name, std::string_view value = "1", bool allowOverride = true);

    /**
     * @brief Clears the external definition set without changing other settings or previous output.
     * @return This instance for chained configuration.
     */
    Preprocessor& ClearDefines();

    /**
     * @brief Enables or disables active include directives independently of extension declarations.
     * @param enabled Defaults to true; source must still enable its GLSL inclusion extension.
     * @return This instance; disabled includes fail before file lookup.
     */
    Preprocessor& SetIncludeEnabled(bool enabled = true);

    /**
     * @brief Copies a search directory for angle includes and quoted-include fallback.
     * @param directory Borrowed filesystem path; directories are searched in insertion order.
     * @return This instance; invalid embedded NUL is rejected when processing is requested.
     */
    Preprocessor& AddIncludeDirectory(std::string_view directory);

    /**
     * @brief Removes configured include directories, preserving the root source name and results.
     * @return This instance for chained configuration.
     */
    Preprocessor& ClearIncludeDirectories();

    /**
     * @brief Sets the root filename used as the base for quoted relative include lookup.
     * @param name Borrowed path copied into configuration; empty selects the current directory.
     * @return This instance; root __FILE__ retains the existing numeric source-string semantics.
     */
    Preprocessor& SetSourceName(std::string_view name);

    /**
     * @brief Bounds active include nesting to stop unguarded recursive inclusion.
     * @param depth Maximum active depth; zero selects the default limit of 64.
     * @return This instance for chained configuration.
     */
    Preprocessor& SetMaxIncludeDepth(std::size_t depth);

    /**
     * @brief Defers version and extension support checks to a downstream compiler.
     * @param enabled Whether to enable glslang OnlyPreprocessor compatibility; syntax stays
     * checked.
     * @return This instance for chained configuration.
     */
    Preprocessor& SetPreprocessOnly(bool enabled = true);

    /**
     * @brief Selects pinned glslang validation, macro capabilities and legacy preprocessing
     * behavior.
     * @param enabled Whether to match the reference frontend while retaining input validation.
     * @return This instance; default false preserves the strict project policy.
     */
    Preprocessor& SetGlslangCompatibility(bool enabled = true);

    /**
     * @brief Makes emitted extension string literals safe to read through a separate lexer.
     * @param enabled Whether to re-escape decoded quotes, backslashes and control bytes.
     * @return This instance for chained configuration.
     */
    Preprocessor& SetEscapedOutputStrings(bool enabled = true);

    /**
     * @brief Retains token boundaries when a separately configured parser reads pragma directives.
     * @param enabled Whether to separate pragma operands and preserve directive line boundaries.
     * @return This instance for chained configuration.
     */
    Preprocessor& SetSeparatedOutputPragmas(bool enabled = true);

    /**
     * @brief Selects the source stage for glslang-compatible version and extension checks.
     * @param stage Source stage; vertex is the default.
     * @return This instance for chained configuration.
     */
    Preprocessor& SetShaderStage(ShaderStage stage);

    /**
     * @brief Sets the client environment used by subsequent processing requests.
     * @param target Source, OpenGL SPIR-V or Vulkan with its default SPIR-V version.
     * @return This instance for chained configuration.
     */
    Preprocessor& SetTarget(GLSLTarget target);

    /**
     * @brief Selects historical Mesa glcpp preprocessing and expression rules.
     * @param enabled Whether to enable the explicit Mesa compatibility mode.
     * @return This instance for chained configuration.
     */
    Preprocessor& SetMesaCompatibility(bool enabled = true);

    /**
     * @brief Controls whether backslash-newline sequences remain unspliced.
     * @param disabled Whether to disable continuations; takes priority over other continuation
     * rules.
     * @return This instance for chained configuration.
     */
    Preprocessor& SetDisableLineContinuations(bool disabled = true);

    /**
     * @brief Enables older-version line-comment continuations required by WebGL source handling.
     * @param enabled Whether to splice continuations inside older-version line comments.
     * @return This instance for chained configuration.
     */
    Preprocessor& SetAllowCommentContinuations(bool enabled = true);

    /**
     * @brief Selects the older WebGL validator policy for macro-generated defined operators.
     * @param enabled Whether to reject defined when it originates in a macro replacement.
     * @return This instance for chained configuration.
     */
    Preprocessor& SetRejectMacroDefined(bool enabled = true);

    /**
     * @brief Preprocesses an explicitly sized source without retaining the input view.
     * @param source Borrowed source bytes, which need not be NUL-terminated; empty views are valid.
     * Embedded NUL is rejected. A live readable buffer must cover every nonempty input view.
     * @return True on success; false on preprocessing, argument or C allocation errors. Inspect
     * GetStatus and GetDiagnostics on failure; partial output may be available through GetSource.
     */
    bool Process(std::string_view source);

    /**
     * @brief Concatenates source views without separators while retaining physical source indices.
     * @param sources Borrowed source views; an empty vector is empty input. Each view follows the
     * Process lifetime and NUL rules. Input views may refer to this object's preceding output.
     * @return True on success; false on the same errors as Process. C++ preparation exceptions
     * propagate and preserve the previous result.
     */
    bool ProcessSources(const std::vector<std::string_view>& sources);

    /**
     * @brief Borrows the latest preprocessed source, including partial output after an error.
     * @return View into owned output, or an empty view before processing or after ownership moves.
     */
    std::string_view GetSource() const noexcept;

    /**
     * @brief Borrows the latest errors and warnings, with a fallback message for C interface
     * errors.
     * @return Diagnostic view, or an empty view before processing or when no diagnostics occurred.
     */
    std::string_view GetDiagnostics() const noexcept;

    /**
     * @brief Borrows the active extension directives recorded during the latest processing call.
     * @return Ordered records with name, behavior, source and line. Inactive branches are omitted;
     * repeated directives are retained. The reference is invalidated by processing or destruction.
     * These are source directives, distinct from host capabilities configured by AddExtension.
     */
    const std::vector<ExtensionDirective>& GetExtensions() const noexcept;

    /**
     * @brief Reads the latest processing status without running another request.
     * @return NOT_RUN before processing or after moving out; otherwise the mapped C result code.
     */
    Status GetStatus() const noexcept;

private:

    /**
     * @brief Opaque settings and result owner, defined only in preprocess-cxxwrap.cc.
     */
    struct Impl;

    /**
     * @brief Lazily restores a default implementation when a moved-from instance is reused.
     * @return Owned implementation; allocation exceptions propagate to the caller.
     */
    Impl& GetImpl();

    /**
     * @brief Exclusively owned implementation; null only after ownership has moved out.
     */
    std::unique_ptr<Impl> impl_;
};

}

#endif
