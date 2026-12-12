/**
 * @file spirv-emitter.h
 * @brief Exposes direct Vulkan SPIR-V generation from the shared frontend.
 */

#ifndef XOS_GLSL_EMITTER_SPIR_V_SPIRV_EMITTER_H
#define XOS_GLSL_EMITTER_SPIR_V_SPIRV_EMITTER_H

#include "../../codegen.h"
#include "../../../program.h"

#include <cstdint>
#include <vector>

namespace XOS::Glsl {

/**
 * @brief Stateless binary backend. Concurrent calls require separate outputs and stable ASTs.
 * @code
 * std::vector<std::uint32_t> words;
 * GLSL::Codegen::Diagnostic error;
 * bool ok = XOS::Glsl::SpirvEmitter::Generate(program, words, &error);
 * @endcode
 */
class SpirvEmitter final {
public:

    /**
     * @brief The default uses 1.0 for classic stages and 1.4 for ray and mesh stages.
     */
    enum class Version {
        /**
         * @brief Preserve the stage-specific minimum.
         */
        AUTOMATIC,
        /**
         * @brief Use the core StorageBuffer class for classic stages on Vulkan 1.1.
         */
        SPIRV_1_3,
        /**
         * @brief Use 1.4 even for classic stages with a compatible Vulkan client.
         */
        SPIRV_1_4
    };

    /**
     * @brief Emits SPIR-V from a typed GLSL AST, independent of source text.
     * @param program Borrowed until this call returns. Keep its compiler or bundle alive.
     * @param words Caller-owned output, replaced on success and preserved on failure.
     * @param diagnostic Optional owned failure detail, cleared on success.
     * @param version Target instruction version and interface rules.
     * @return True for a complete module, false for an invalid or unsupported program.
     * @throws std::bad_alloc If storage cannot be acquired.
     */
    [[nodiscard]] static bool Generate(
        const GLSL::Program&        program,
        std::vector<std::uint32_t>& words,
        GLSL::Codegen::Diagnostic*  diagnostic = nullptr,
        Version                     version    = Version::AUTOMATIC);

    /**
     * @brief Emits a previously checked AST without repeating semantic analysis.
     * @pre Single-stage CheckLink succeeded and the AST has not changed.
     * @param program Borrowed until this call returns. Keep its compiler or bundle alive.
     * @param words Caller-owned output, replaced on success and preserved on failure.
     * @param diagnostic Optional owned failure detail, cleared on success.
     * @param version Target instruction version and interface rules.
     * @return True for a complete module, false for an invalid or unsupported program.
     * @throws std::bad_alloc If storage cannot be acquired.
     */
    [[nodiscard]] static bool GenerateValidated(
        const GLSL::Program&        program,
        std::vector<std::uint32_t>& words,
        GLSL::Codegen::Diagnostic*  diagnostic = nullptr,
        Version                     version    = Version::AUTOMATIC);
};

}

#endif
