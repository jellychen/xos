/**
 * @file compiler.h
 * @brief Exposes a reusable, isolated GLSL and ESSL compiler instance.
 */

#ifndef GLSL_COMPILER_H
#define GLSL_COMPILER_H

#include "compile-options.h"
#include "program/program.h"
#include <cstddef>
#include <initializer_list>
#include <memory>
#include <string_view>

namespace GLSL {

class OptPass;
class Preprocessor;

/**
 * @brief Owns the frontend, memory pools and optimization responsibility chain.
 *
 * Different instances may compile simultaneously. One instance can move between threads
 * with synchronized handoff between calls. Reads of its borrowed output and calls on
 * that instance require external synchronization. Destruction releases all owned storage.
 */
class Compiler final {
public:

    /**
     * @brief Outcome of the most recent compilation.
     */
    enum class Status {
        /**
         * @brief No compilation has been attempted.
         */
        NOT_COMPILED,

        /**
         * @brief Preprocessing, parsing and all selected passes completed.
         */
        SUCCESS,

        /**
         * @brief Request settings use a stage outside the supported stage enumeration.
         */
        INVALID_OPTIONS,

        /**
         * @brief The preprocessor reported a failed request.
         */
        PREPROCESSING_FAILED,

        /**
         * @brief The parser or streaming lexer rejected the preprocessed source.
         */
        PARSING_FAILED,

        /**
         * @brief A compilation stage or custom pass threw an exception.
         */
        EXCEPTION,
    };

    /**
     * @brief Creates an independent frontend with an empty optimization chain.
     */
    Compiler();

    /**
     * @brief Destroys the current tree, output, configuration and retained pools.
     */
    ~Compiler();

    Compiler(const Compiler&)            = delete;
    Compiler& operator=(const Compiler&) = delete;

    /**
     * @brief Replaces the optimization chain and its execution order.
     * @param passes Borrowed pass pointers. Pass objects must outlive the configuration.
     * @param count Number of entries, or zero to clear the chain.
     */
    void SetOptimizationPasses(const OptPass* const* passes, std::size_t count);

    /**
     * @brief Replaces the chain from a short ordered list of pass pointers.
     * @param passes Borrowed passes, kept alive by the caller.
     */
    void SetOptimizationPasses(std::initializer_list<const OptPass*> passes);

    /**
     * @brief Selects condition folding followed by dead code removal.
     */
    void UseDefaultOptimization();

    /**
     * @brief Compiles one shader through all configured stages, reusing this instance's pools.
     * @param source Raw shader text borrowed until this call returns.
     * @param options Profile, fallback version, stage, target and logical filename.
     * @return Borrowed program valid until the next Compile or destruction. An empty
     *         program indicates failure or a pass that removed the root. GetStatus
     *         distinguishes these outcomes.
     */
    [[nodiscard]] Program Compile(std::string_view source, const CompileOptions& options = {}) &;

    /**
     * @brief Exposes the per-instance preprocessor for defining macros and configuring includes.
     * @return Borrowed configuration owner. Calling Process directly invalidates source views.
     */
    Preprocessor& GetPreprocessor() noexcept;

    /**
     * @brief Reads the most recent outcome without retaining a separate result object.
     * @return Current compilation status.
     */
    Status GetStatus() const noexcept;

    /**
     * @brief Exposes the front-end diagnostic for the most recent failed request.
     * @return Borrowed message valid until the next compilation or destruction.
     */
    std::string_view GetDiagnostics() const noexcept;

    /**
     * @brief Returns the owned preprocessed bytes referenced by current AST source spans.
     * @return Borrowed source until the next request.
     */
    std::string_view GetPreprocessedSource() const noexcept;

private:

    /**
     * @brief Hides stage implementations and the pass sequence from public includes.
     */
    struct Impl;

    /**
     * @brief Storage owned exclusively by this compiler instance.
     */
    std::unique_ptr<Impl> impl_;
};

}

#endif
