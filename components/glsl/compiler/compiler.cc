/**
 * @file compiler.cc
 * @brief Composes the reusable stages into a per-instance compilation pipeline.
 */

#include "compiler.h"
#include "ast/ir-aggregate.h"
#include "lexical/lexical-cxxwrap.h"
#include "opt/opt-condition-folding.h"
#include "opt/opt-dead-code.h"
#include "opt/opt-optimizer.h"
#include "parser/parser-cxxwrap.h"
#include "preprocesser/preprocess-cxxwrap.h"
#include <array>
#include <stdexcept>
#include <string>
#include <vector>

namespace GLSL {

namespace {

/**
 * @brief Maps IR stage ordinals to the preprocessor API's ordering.
 */
constexpr std::array kStageMap{
    ShaderStage::VERTEX,
    ShaderStage::TESS_CONTROL,
    ShaderStage::TESS_EVALUATION,
    ShaderStage::GEOMETRY,
    ShaderStage::FRAGMENT,
    ShaderStage::COMPUTE,
    ShaderStage::RAY_GENERATION,
    ShaderStage::RAY_INTERSECTION,
    ShaderStage::RAY_ANY_HIT,
    ShaderStage::RAY_CLOSEST_HIT,
    ShaderStage::RAY_MISS,
    ShaderStage::RAY_CALLABLE,
    ShaderStage::TASK,
    ShaderStage::MESH,
};
static_assert(kStageMap.size() == static_cast<std::size_t>(IrShaderStage::EShLangCount));

}

/**
 * @brief Holds mutable frontend state and the ordered optimization chain.
 */
struct Compiler::Impl {
    /**
     * @brief Source normalization and macro settings for this instance.
     */
    Preprocessor preprocessor_;

    /**
     * @brief Streaming lexer reused without storing a complete token array.
     */
    LexicalAnalyzer lexer_;

    /**
     * @brief Parser and arena that own original and synthesized nodes.
     */
    Parser parser_;

    /**
     * @brief Ordered borrowed handlers for subsequent requests.
     */
    std::vector<const OptPass*> passes_;

    /**
     * @brief Owns the diagnostic filename borrowed by the current program view.
     */
    std::string source_name_;

    /**
     * @brief Status of the most recent compilation.
     */
    Status status_ = Status::NOT_COMPILED;
};

/**
 * @brief Constructs all independent stages and sets the upstream-compatible source output mode.
 */
Compiler::Compiler() : impl_(std::make_unique<Impl>()) {
    impl_->preprocessor_.SetGlslangCompatibility()
        .SetEscapedOutputStrings()
        .SetSeparatedOutputPragmas();
}

/**
 * @brief Releases stage objects and their instance-owned allocations.
 */
Compiler::~Compiler() = default;

/**
 * @brief Copies the pass order once, leaving pass ownership with the caller.
 * @param passes Pointers to pass handlers.
 * @param count Number of records, including any null entries.
 */
void Compiler::SetOptimizationPasses(const OptPass* const* passes, std::size_t count) {
    if (count == 0) {
        impl_->passes_.clear();
        return;
    }
    if (passes == nullptr) {
        throw std::invalid_argument("Missing optimization pass array");
    }

    impl_->passes_.assign(passes, passes + count);
}

/**
 * @brief Stores the supplied initializer list as the new chain.
 * @param passes Handlers in execution order.
 */
void Compiler::SetOptimizationPasses(std::initializer_list<const OptPass*> passes) {
    SetOptimizationPasses(passes.begin(), passes.size());
}

/**
 * @brief Configures the built-in chain using immutable handlers shared across instances.
 */
void Compiler::UseDefaultOptimization() {
    static const OptConditionFolding fold;
    static const OptDeadCode         prune;
    SetOptimizationPasses({&fold, &prune});
}

/**
 * @brief Runs preprocessing, streaming tokenization, parsing and the configured handler chain.
 * @param source Original shader text, borrowed only during this call.
 * @param options Per-request settings.
 * @return Borrowed program from this instance, or an empty view.
 */
Program Compiler::Compile(std::string_view source, const CompileOptions& options) & {
    auto&      state = *impl_;
    const auto stage = static_cast<std::size_t>(options.stage_);
    if (stage >= kStageMap.size()) {
        state.parser_.Clear();
        state.status_ = Status::INVALID_OPTIONS;
        return {};
    }

    try {
        const bool es      = options.essl_;
        const auto version = options.default_version_ != 0 ? options.default_version_
                             : es                          ? 100
                                                           : 110;
        state.preprocessor_.SetGles(es)
            .SetDefaultVersion(version)
            .SetShaderStage(kStageMap[stage])
            .SetTarget(options.target_)
            .SetSourceName(options.source_name_);
        if (!state.preprocessor_.Process(source)) {
            state.parser_.Clear();
            state.status_ = Status::PREPROCESSING_FAILED;
            return {};
        }

        LexOptions lex;
        lex.profile_      = es ? LexProfile::ESSL : LexProfile::GLSL;
        lex.version_      = static_cast<std::uint16_t>(version);
        lex.vertex_stage_ = options.stage_ == IrShaderStage::EShLangVertex;
        lex.target_       = options.target_;
        state.lexer_.Configure(lex);
        state.parser_.SetTarget(options.target_);
        state.parser_.SetStandardDoWhileScope(options.standard_do_while_scope_);
        IrNode* tree = state.parser_.ParseMutable(
            state.preprocessor_.GetSource(), state.lexer_, options.stage_);
        if (tree == nullptr) {
            state.status_ = Status::PARSING_FAILED;
            return {};
        }

        state.source_name_ = options.source_name_;
        const auto view    = [&](const IrNode* root) {
            return Program(
                root,
                state.preprocessor_.GetSource(),
                options.stage_,
                state.source_name_,
                state.parser_.GetVersion(),
                state.parser_.IsEssl(),
                options.target_,
                state.parser_.GetDirectives());
        };
        /*
         * Folding can erase ill-typed branches. Preserve an invalid tree for
         * callers of CheckSemantics and CheckLink to diagnose at its original
         * location. Translation units without an entry point may be libraries.
         */
        if (!state.passes_.empty() && !view(tree).CheckSemantics()) {
            tree = Optimizer{}.Run(
                tree, state.parser_.GetArena(), state.passes_.data(), state.passes_.size());
        }
        state.status_ = Status::SUCCESS;
        return view(tree);
    } catch (...) {
        state.parser_.Clear();
        state.status_ = Status::EXCEPTION;
        throw;
    }
}

/**
 * @brief Returns the preprocessing configuration owner of this instance.
 * @return Borrowed preprocessor.
 */
Preprocessor& Compiler::GetPreprocessor() noexcept {
    return impl_->preprocessor_;
}

/**
 * @brief Reports whether the last request reached the end of the chain.
 * @return Last compilation outcome.
 */
Compiler::Status Compiler::GetStatus() const noexcept {
    return impl_->status_;
}

/**
 * @brief Returns the preprocessor or parser message for the last request.
 * @return Borrowed diagnostic text, or an empty view on success.
 */
std::string_view Compiler::GetDiagnostics() const noexcept {
    switch (impl_->status_) {
    case Status::INVALID_OPTIONS:      return "Invalid shader stage";
    case Status::PREPROCESSING_FAILED: return impl_->preprocessor_.GetDiagnostics();
    case Status::PARSING_FAILED:       return impl_->parser_.GetError().message_;
    default:                           return {};
    }
}

/**
 * @brief Provides the byte buffer addressed by current AST spans.
 * @return Borrowed preprocessed source.
 */
std::string_view Compiler::GetPreprocessedSource() const noexcept {
    return impl_->preprocessor_.GetSource();
}

}
