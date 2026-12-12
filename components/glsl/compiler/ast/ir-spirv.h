/**
 * @file ir-spirv.h
 * @brief Retains SPIR-V intrinsic instruction, requirement, decoration and type data.
 */

#ifndef GLSL_IR_SPIRV_H
#define GLSL_IR_SPIRV_H

#include <map>
#include <memory_resource>
#include <set>
#include <string_view>
#include <variant>
#include <vector>

namespace GLSL {

/**
 * @brief Forward declarations for borrowed semantic graph references.
 */
class IrTyped;
class IrConstantUnion;
struct IrType;

/**
 * @brief Explicit instruction set and opcode; id -1 means unspecified.
 */
struct IrSpirvInstruction {
    /**
     * @brief Arena-backed instruction set name; empty selects core SPIR-V.
     */
    std::string_view set_ = {};

    /**
     * @brief Core or extended instruction number.
     */
    int id_ = -1;
};

/**
 * @brief Required extension names and capability enumerants.
 */
struct IrSpirvRequirement {
    /**
     * @brief Uses the default memory resource when constructed outside a parser arena.
     */
    IrSpirvRequirement() = default;

    /**
     * @brief Uses the AST arena for the deduplicated requirement sets.
     * @param resource Storage shared with the shader's AST.
     */
    explicit IrSpirvRequirement(std::pmr::memory_resource* resource)
        : extensions_(resource), capabilities_(resource) {
    }

    /**
     * @brief Required SPIR-V extensions.
     */
    std::pmr::set<std::string_view> extensions_;

    /**
     * @brief Required SPIR-V capability values.
     */
    std::pmr::set<int> capabilities_;
};

/**
 * @brief Execution modes preserve literal and ID operands separately.
 */
struct IrSpirvExecutionMode {
    /**
     * @brief Uses the default memory resource when constructed outside a parser arena.
     */
    IrSpirvExecutionMode() = default;

    /**
     * @brief Uses the AST arena for the modes and their operand lists.
     * @param resource Storage shared with the shader's AST.
     */
    explicit IrSpirvExecutionMode(std::pmr::memory_resource* resource)
        : modes_(resource), mode_ids_(resource) {
    }

    /**
     * @brief Mode enumerant to borrowed literal operands.
     */
    std::pmr::map<int, std::pmr::vector<const IrConstantUnion*>> modes_;

    /**
     * @brief Mode enumerant to borrowed ID operands.
     */
    std::pmr::map<int, std::pmr::vector<const IrTyped*>> mode_ids_;
};

/**
 * @brief Module metadata retained independently of executable statements.
 */
struct IrSpirvModule {
    /**
     * @brief Supplies one arena for requirements and execution mode operands.
     * @param resource Storage shared with the shader's AST.
     */
    explicit IrSpirvModule(std::pmr::memory_resource* resource)
        : requirements_(resource), execution_modes_(resource) {
    }

    /**
     * @brief Extension and capability requirements collected across the shader.
     */
    IrSpirvRequirement requirements_;

    /**
     * @brief Literal and ID execution modes declared at shader scope.
     */
    IrSpirvExecutionMode execution_modes_;

    /**
     * @brief Selects the Vulkan memory model for the shader module.
     */
    bool vulkan_memory_model_ = false;

    /**
     * @brief Requests the SPIR-V replicated-composites representation.
     */
    bool replicated_composites_ = false;

    /**
     * @brief Makes subsequent shader-stage output declarations invariant.
     */
    bool invariant_outputs_ = false;
};

/**
 * @brief Decoration operands preserve literal, ID and string forms separately.
 */
struct IrSpirvDecorate {
    /**
     * @brief Uses the default memory resource when constructed outside a parser arena.
     */
    IrSpirvDecorate() = default;

    /**
     * @brief Uses the AST arena for decorations and all their operands.
     * @param resource Storage shared with the shader's AST.
     */
    explicit IrSpirvDecorate(std::pmr::memory_resource* resource)
        : decorates_(resource), decorate_ids_(resource), decorate_strings_(resource) {
    }

    /**
     * @brief Decoration enumerant to borrowed literal operands.
     */
    std::pmr::map<int, std::pmr::vector<const IrConstantUnion*>> decorates_;

    /**
     * @brief Decoration enumerant to borrowed ID operands.
     */
    std::pmr::map<int, std::pmr::vector<const IrTyped*>> decorate_ids_;

    /**
     * @brief Decoration enumerant to borrowed string operands.
     */
    std::pmr::map<int, std::pmr::vector<const IrConstantUnion*>> decorate_strings_;
};

/**
 * @brief Type parameters distinguish constant-expression arguments from type arguments.
 */
using IrSpirvTypeParameter = std::variant<const IrConstantUnion*, const IrType*>;

/**
 * @brief SPIR-V type instruction and its ordered typed parameters.
 */
struct IrSpirvType {
    /**
     * @brief Uses the default memory resource when constructed outside a parser arena.
     */
    IrSpirvType() = default;

    /**
     * @brief Allocates type operands from the resource that owns the AST.
     * @param resource Storage for the ordered operand list.
     */
    explicit IrSpirvType(std::pmr::memory_resource* resource) : type_params_(resource) {
    }

    /**
     * @brief Instruction declaring the explicit SPIR-V type.
     */
    IrSpirvInstruction spirv_inst_ = {};

    /**
     * @brief Ordered borrowed constant or type arguments.
     */
    std::pmr::vector<IrSpirvTypeParameter> type_params_;
};

}  // namespace GLSL

#endif
