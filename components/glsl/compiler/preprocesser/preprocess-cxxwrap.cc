/**
 * @file preprocess-cxxwrap.cc
 * @brief Isolates the request engine and reuses source storage for the public C++ facade.
 */

#include "preprocess-cxxwrap.h"

#include <map>
#include <string>
#include <utility>
#include "pp-pool-alloc.h"
#include "pp-process.h"

namespace GLSL {

/**
 * @brief Owns configuration and C result buffers without exporting their types to callers.
 */
struct Preprocessor::Impl {
    /**
     * @brief Releases result buffers through the same C interface that allocated them.
     */
    ~Impl() {
        glsl_preprocess_result_destroy(&result_);
    }

    /**
     * @brief Prepares borrowed C arrays and replaces the result only after preparation succeeds.
     * @param sources Borrowed array of count explicitly sized source views; null is valid for zero.
     * @param count Number of source views, each valid for the duration of this call.
     * @return True on success; false for a C interface or preprocessing error. Preparation
     * exceptions preserve the previous result. Source views into that result remain live until the
     * C interface has consumed them.
     */
    bool Run(const std::string_view* sources, std::size_t count) {
        auto& pointers = source_pointers_;
        auto& lengths  = source_lengths_;
        pointers.clear();
        lengths.clear();
        pointers.reserve(count);
        lengths.reserve(count);
        for (std::size_t i = 0; i < count; ++i) {
            pointers.push_back(sources[i].empty() ? "" : sources[i].data());
            lengths.push_back(sources[i].size());
        }

        auto& extensions = extension_pointers_;
        extensions.clear();
        extensions.reserve(extensions_.size());
        bool invalidExtension = false;
        for (const auto& name : extensions_) {
            extensions.push_back(name.c_str());
            invalidExtension = invalidExtension || name.find('\0') != std::string::npos;
        }
        auto& defines = define_records_;
        defines.clear();
        defines.reserve(defines_.size());
        bool invalidDefine = false;
        for (const auto& entry : defines_) {
            invalidDefine = invalidDefine || entry.first.find('\0') != std::string::npos ||
                            entry.second.first.find('\0') != std::string::npos;
            defines.push_back(
                {entry.first.c_str(), entry.second.first.c_str(), entry.second.second});
        }
        auto& includeDirectories = include_pointers_;
        includeDirectories.clear();
        includeDirectories.reserve(include_directories_.size());
        bool invalidPath = source_name_.find('\0') != std::string::npos;
        for (const auto& path : include_directories_) {
            invalidPath = invalidPath || path.find('\0') != std::string::npos;
            includeDirectories.push_back(path.c_str());
        }
        GLSLPreprocessOptions options    = options_;
        options.extensions_              = extensions.data();
        options.extension_count_         = extensions.size();
        options.defines_                 = defines.data();
        options.define_count_            = defines.size();
        options.include_directories_     = includeDirectories.data();
        options.include_directory_count_ = includeDirectories.size();
        options.source_name_             = source_name_.c_str();

        // Write into the spare buffer because a source view may refer to the published output.
        pending_source_.clear();
        GLSLPreprocessResult                                                             next{};
        std::unique_ptr<GLSLPreprocessResult, decltype(&glsl_preprocess_result_destroy)> nextGuard(
            &next, glsl_preprocess_result_destroy);
        Status status = Status::INVALID_ARGUMENT_OR_ALLOCATION_FAILURE;
        if (!invalidExtension && !invalidDefine && !invalidPath) {
            status = static_cast<Status>(PpProcessSources(
                pool_, count, pointers.data(), lengths.data(), &options, &next, &pending_source_));
        }
        if (status == Status::INVALID_ARGUMENT_OR_ALLOCATION_FAILURE) {
            pending_source_.clear();
        }
        auto& directives = pending_directives_;
        directives.resize(next.extension_count_);
        for (std::size_t i = 0; i < next.extension_count_; ++i) {
            const auto& entry     = next.extensions_[i];
            auto&       directive = directives[i];
            directive.name_       = entry.name_;
            directive.behavior_   = entry.behavior_;
            directive.source_     = entry.source_;
            directive.line_       = entry.line_;
        }
        glsl_preprocess_result_destroy(&result_);
        result_ = next;
        next    = {};
        source_.swap(pending_source_);
        extension_directives_.swap(directives);
        status_ = status;
        return status_ == Status::SUCCESS;
    }

    /**
     * @brief Reusable temporary pages released when this instance is destroyed.
     */
    TPoolAllocator pool_;

    /**
     * @brief C option values; extension pointers are populated only in a request-local copy.
     */
    GLSLPreprocessOptions options_{};

    /**
     * @brief Owned extension names; no pointers into caller strings survive configuration.
     */
    std::vector<std::string> extensions_;

    /**
     * @brief Owned macro-name set with replacement text and source-override policy per entry.
     */
    std::map<std::string, std::pair<std::string, bool>> defines_;

    /**
     * @brief Reused metadata buffers; input bytes remain borrowed only during Run.
     */
    std::vector<const char*> source_pointers_;

    /**
     * @brief Reused explicit source lengths corresponding to source_pointers_.
     */
    std::vector<std::size_t> source_lengths_;

    /**
     * @brief Reusable array of extension names passed to the C interface during Run.
     */
    std::vector<const char*> extension_pointers_;

    /**
     * @brief Reusable array of host macro records borrowing the configured names and values.
     */
    std::vector<GLSLPreprocessDefine> define_records_;

    /**
     * @brief Reusable array of include paths borrowing the configured directories.
     */
    std::vector<const char*> include_pointers_;

    /**
     * @brief Owned search directories, borrowed only by request-local C option arrays.
     */
    std::vector<std::string> include_directories_;

    /**
     * @brief Owned root filename used for relative include lookup.
     */
    std::string source_name_;

    /**
     * @brief Owned public C++ extension directive records from the last completed request.
     */
    std::vector<ExtensionDirective> extension_directives_;

    /**
     * @brief Reused staging storage for the next result, preserving the current result on failure.
     */
    std::vector<ExtensionDirective> pending_directives_;

    /**
     * @brief Last published source, which can be borrowed as the next request's input.
     */
    std::string source_;

    /**
     * @brief Reusable source buffer dedicated to the active request until it is published.
     */
    std::string pending_source_;

    /**
     * @brief Owned diagnostic and directive allocations from the last request.
     */
    GLSLPreprocessResult result_{};

    /**
     * @brief Latest request status; NOT_RUN until the first request completes.
     */
    Status status_ = Status::NOT_RUN;
};

/**
 * @brief Allocates an isolated implementation with strict desktop GLSL 110 defaults.
 *
 * Construction owns all subsequent results; allocation failure propagates as std::bad_alloc.
 */
Preprocessor::Preprocessor() : impl_(std::make_unique<Impl>()) {
}

/**
 * @brief Destroys the implementation and releases its C-owned output and diagnostic buffers.
 *
 * Every previously returned result view becomes invalid unless ownership was moved elsewhere.
 */
Preprocessor::~Preprocessor() = default;

/**
 * @brief Transfers the implementation without copying settings or moving result buffers.
 * @param other Source instance, left empty with NOT_RUN status and reusable default state.
 */
Preprocessor::Preprocessor(Preprocessor&& other) noexcept = default;

/**
 * @brief Releases previous ownership and takes another instance's complete implementation.
 * @param other Source instance, left empty and reusable; self-move leaves this object unchanged.
 * @return This instance, owning the transferred settings and results. Views into its previous
 * result are invalidated; views into the transferred result retain their buffer addresses.
 */
Preprocessor& Preprocessor::operator=(Preprocessor&& other) noexcept {
    if (this != &other) {
        impl_ = std::move(other.impl_);
    }

    return *this;
}

/**
 * @brief Returns the implementation, recreating default state for a moved-from instance.
 * @return Non-null owned implementation reference. Its lazy allocation may throw std::bad_alloc.
 */
Preprocessor::Impl& Preprocessor::GetImpl() {
    if (!impl_) {
        impl_ = std::make_unique<Impl>();
    }

    return *impl_;
}

/**
 * @brief Selects the fallback ES profile without altering an already produced result.
 * @param enabled True selects ES 100 by default; false selects desktop GLSL 110 by default.
 * A configured fallback version or an explicit source version directive can override the version.
 * @return This instance so configuration calls can be chained.
 */
Preprocessor& Preprocessor::SetGles(bool enabled) {
    GetImpl().options_.gles_ = enabled;
    return *this;
}

/**
 * @brief Changes the fallback version used when input has no explicit version directive.
 * @param version Supported language version, or zero for the selected profile's default.
 * Unsupported values are validated by the preprocessing interface when a request is run.
 * @return This instance; the previous output and diagnostics remain available.
 */
Preprocessor& Preprocessor::SetDefaultVersion(int version) {
    GetImpl().options_.default_version_ = version;
    return *this;
}

/**
 * @brief Copies one explicitly sized extension name into owned configuration storage.
 * @param name Borrowed GL_-prefixed identifier. It need not end in NUL and can expire after this
 * call. Invalid identifiers and embedded NUL are rejected when processing is requested.
 * @return This instance. Allocation exceptions propagate without appending a partial name.
 */
Preprocessor& Preprocessor::AddExtension(std::string_view name) {
    GetImpl().extensions_.emplace_back(name.empty() ? "" : name.data(), name.size());
    return *this;
}

/**
 * @brief Removes supported extension names while preserving other settings and previous results.
 * @return This instance for chained configuration.
 */
Preprocessor& Preprocessor::ClearExtensions() {
    GetImpl().extensions_.clear();
    return *this;
}

/**
 * @brief Inserts or updates an owned external definition by its unique macro name.
 * @param name Borrowed identifier, which need not be NUL-terminated; copied before returning.
 * @param value Borrowed replacement text; empty text defines an empty macro. Invalid input and
 * embedded NUL are rejected by Process rather than silently truncated.
 * @param allowOverride True permits the first source replacement of the injected definition;
 * false rejects every active source redefinition or undefinition without modifying the macro.
 * @return This instance for chained configuration. C++ allocation exceptions propagate.
 */
Preprocessor&
Preprocessor::AddDefine(std::string_view name, std::string_view value, bool allowOverride) {
    GetImpl().defines_.insert_or_assign(
        std::string(name.empty() ? "" : name.data(), name.size()),
        std::make_pair(
            std::string(value.empty() ? "" : value.data(), value.size()), allowOverride));
    return *this;
}

/**
 * @brief Removes configured external macros while retaining other options and previous results.
 * @return This instance for chained configuration; no preprocessing is performed.
 */
Preprocessor& Preprocessor::ClearDefines() {
    GetImpl().defines_.clear();
    return *this;
}

/**
 * @brief Sets the host's include availability without bypassing GLSL extension requirements.
 * @param enabled True permits include handling by default; false rejects active directives.
 * @return This instance, preserving previous results and extension directive records.
 */
Preprocessor& Preprocessor::SetIncludeEnabled(bool enabled) {
    GetImpl().options_.disable_includes_ = !enabled;
    return *this;
}

/**
 * @brief Copies a directory into the ordered include search list.
 * @param directory Borrowed directory path, which need not be NUL-terminated.
 * @return This instance; allocation exceptions propagate without appending partial configuration.
 */
Preprocessor& Preprocessor::AddIncludeDirectory(std::string_view directory) {
    GetImpl().include_directories_.emplace_back(
        directory.empty() ? "" : directory.data(), directory.size());
    return *this;
}

/**
 * @brief Clears include search directories without changing the root filename or previous result.
 * @return This instance for chained configuration.
 */
Preprocessor& Preprocessor::ClearIncludeDirectories() {
    GetImpl().include_directories_.clear();
    return *this;
}

/**
 * @brief Copies a logical root path used to resolve includes beside the root source.
 * @param name Borrowed filename; an empty view selects current-working-directory resolution.
 * @return This instance; no input file is read by this setter.
 */
Preprocessor& Preprocessor::SetSourceName(std::string_view name) {
    GetImpl().source_name_.assign(name.empty() ? "" : name.data(), name.size());
    return *this;
}

/**
 * @brief Sets the active include nesting limit while preserving all other configuration.
 * @param depth Maximum active include depth; zero restores the default limit of 64.
 * @return This instance for chained configuration.
 */
Preprocessor& Preprocessor::SetMaxIncludeDepth(std::size_t depth) {
    GetImpl().options_.max_include_depth_ = depth;
    return *this;
}

/**
 * @brief Controls deferred version and extension support validation for glslang compatibility.
 * @param enabled True leaves support validation to a downstream compiler; directive syntax remains
 * checked. False restores strict support validation for subsequent requests.
 * @return This instance; no preprocessing is performed by this setter.
 */
Preprocessor& Preprocessor::SetPreprocessOnly(bool enabled) {
    GetImpl().options_.preprocess_only_ = enabled;
    return *this;
}

/**
 * @brief Configures pinned glslang frontend policies without disabling validation.
 * @param enabled Whether to select glslang-compatible handling for subsequent requests.
 * @return This instance; existing output and diagnostics remain valid.
 */
Preprocessor& Preprocessor::SetGlslangCompatibility(bool enabled) {
    GetImpl().options_.glslang_compatibility_ = enabled;
    return *this;
}

/**
 * @brief Enables lossless spelling of decoded string tokens on the text output path.
 * @param enabled Whether to encode literal payload bytes before emitting source.
 * @return This instance; existing output and diagnostics remain valid.
 */
Preprocessor& Preprocessor::SetEscapedOutputStrings(bool enabled) {
    GetImpl().options_.escape_output_strings_ = enabled;
    return *this;
}

/**
 * @brief Separates pragma operands for a subsequent lexer and parser.
 * @param enabled Whether to separate pragma operands and preserve directive line boundaries.
 * @return This instance for chained configuration.
 */
Preprocessor& Preprocessor::SetSeparatedOutputPragmas(bool enabled) {
    GetImpl().options_.separate_pragma_tokens_ = enabled;
    return *this;
}

/**
 * @brief Records a source stage without linking shader compilation or backend definitions.
 * @param stage Source stage for subsequent compatible preprocessing requests.
 * @return This instance; invalid enum values are rejected during processing.
 */
Preprocessor& Preprocessor::SetShaderStage(ShaderStage stage) {
    GetImpl().options_.stage_ = static_cast<int>(stage);
    return *this;
}

/**
 * @brief Stores the target used by the next preprocessing request.
 * @param target Client environment.
 * @return This instance for chained configuration.
 */
Preprocessor& Preprocessor::SetTarget(GLSLTarget target) {
    GetImpl().options_.target_ = target;
    return *this;
}

/**
 * @brief Selects historical Mesa glcpp rules for subsequent preprocessing requests.
 * @param enabled Whether to use Mesa's preprocessing-number, extension and expression policies.
 * @return This instance; results from any preceding request remain unchanged.
 */
Preprocessor& Preprocessor::SetMesaCompatibility(bool enabled) {
    GetImpl().options_.mesa_compatibility_ = enabled;
    return *this;
}

/**
 * @brief Controls the highest-priority override for backslash-newline splicing.
 * @param disabled True preserves continuations literally, overriding other continuation settings.
 * False restores the language mode's and other configured continuation policies.
 * @return This instance for chained configuration.
 */
Preprocessor& Preprocessor::SetDisableLineContinuations(bool disabled) {
    GetImpl().options_.disable_line_continuations_ = disabled;
    return *this;
}

/**
 * @brief Controls the older-version line-comment continuation policy used by WebGL.
 * @param enabled Whether backslash-newline inside such comments is spliced. The explicit disable
 * override, if set, still takes priority.
 * @return This instance; the setting applies only to subsequent requests.
 */
Preprocessor& Preprocessor::SetAllowCommentContinuations(bool enabled) {
    GetImpl().options_.allow_comment_continuations_ = enabled;
    return *this;
}

/**
 * @brief Selects the older WebGL validator treatment of a macro-generated defined operator.
 * @param enabled True rejects the implementation-policy construct; false uses the default policy.
 * @return This instance for chained configuration.
 */
Preprocessor& Preprocessor::SetRejectMacroDefined(bool enabled) {
    GetImpl().options_.reject_macro_defined_ = enabled;
    return *this;
}

/**
 * @brief Processes one borrowed, explicitly sized source and stores the owned result.
 * @param source Readable source bytes for this call, including non-NUL-terminated buffers or this
 * object's preceding output. Empty views are accepted; embedded NUL is rejected.
 * @return True for successful preprocessing; false for errors described by GetStatus and
 * GetDiagnostics. Preparation exceptions propagate while preserving the preceding result.
 */
bool Preprocessor::Process(std::string_view source) {
    return GetImpl().Run(&source, 1);
}

/**
 * @brief Processes source fragments without inserting separators and retains source numbering.
 * @param sources Borrowed source views valid during this call. Empty vectors and empty views are
 * valid; views may refer to the preceding owned output, which remains alive during processing.
 * @return True for success; false for a reported preprocessing or C interface error. Preparation
 * exceptions propagate without replacing the preceding result; no input view is retained.
 */
bool Preprocessor::ProcessSources(const std::vector<std::string_view>& sources) {
    return GetImpl().Run(sources.data(), sources.size());
}

/**
 * @brief Borrows the most recent owned preprocessed source, including partial output on errors.
 * @return Empty view if no output exists; otherwise a view valid until the next processing call
 * or destruction of its owning implementation. Moving ownership preserves the underlying buffer.
 */
std::string_view Preprocessor::GetSource() const noexcept {
    if (!impl_ || impl_->status_ == Status::NOT_RUN ||
        impl_->status_ == Status::INVALID_ARGUMENT_OR_ALLOCATION_FAILURE) {
        return {};
    }

    return impl_->source_;
}

/**
 * @brief Borrows diagnostic text or supplies a static message when the C interface has no buffer.
 * @return Empty view before processing or without diagnostics; otherwise errors and warnings from
 * the latest request. Owned diagnostic views follow the same lifetime rules as GetSource.
 */
std::string_view Preprocessor::GetDiagnostics() const noexcept {
    if (!impl_) {
        return {};
    }

    if (impl_->status_ == Status::INVALID_ARGUMENT_OR_ALLOCATION_FAILURE) {
        return "Invalid preprocessing arguments or allocation failure.";
    }

    if (!impl_->result_.diagnostics_) {
        return {};
    }

    return impl_->result_.diagnostics_;
}

/**
 * @brief Borrows active #extension records, preserving their source order and locations.
 * @return Owned directive array, or a shared empty array for a moved-from object. Processing
 * replaces the array; moving the implementation preserves its data in the destination object.
 */
const std::vector<ExtensionDirective>& Preprocessor::GetExtensions() const noexcept {
    static const std::vector<ExtensionDirective> empty;
    return impl_ ? impl_->extension_directives_ : empty;
}

/**
 * @brief Reads the latest request status without allocating or modifying state.
 * @return NOT_RUN for unused or moved-from instances; otherwise the exact mapped C result code.
 */
Preprocessor::Status Preprocessor::GetStatus() const noexcept {
    return impl_ ? impl_->status_ : Status::NOT_RUN;
}

}
