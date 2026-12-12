/**
 * @file module.h
 * @brief Assembles independent SPIR-V sections and interns typed declarations.
 */

#ifndef XOS_GLSL_EMITTER_SPIR_V_MODULE_H
#define XOS_GLSL_EMITTER_SPIR_V_MODULE_H

#include "encoding.h"
#include "feedback-range.h"
#include "../../../../ast/ir-nodes.h"
#include "../../codegen.h"
#include "../../../program.h"

#include <cstddef>
#include <initializer_list>
#include <map>
#include <memory_resource>
#include <span>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace XOS::Glsl::Detail {

using GLSL::Codegen;
using GLSL::Declaration;
using GLSL::IrAggregate;
using GLSL::IrBasicType;
using GLSL::IrBinary;
using GLSL::IrBranch;
using GLSL::IrChildRole;
using GLSL::IrConstantUnion;
using GLSL::IrConstantValue;
using GLSL::IrLayoutMatrix;
using GLSL::IrLayoutPacking;
using GLSL::IrLoop;
using GLSL::IrNode;
using GLSL::IrOperatorKind;
using GLSL::IrQualifier;
using GLSL::IrSamplerDim;
using GLSL::IrSelection;
using GLSL::IrShaderStage;
using GLSL::IrStorageQualifier;
using GLSL::IrSwitch;
using GLSL::IrSymbol;
using GLSL::IrSyntaxKind;
using GLSL::IrType;
using GLSL::IrTyped;
using GLSL::IrUnary;
using GLSL::Program;

using Words   = std::pmr::vector<Word>;
using Basic   = IrBasicType;
using Op      = IrOperatorKind;
using Role    = IrChildRole;
using Syntax  = IrSyntaxKind;
using Storage = IrStorageQualifier;
using Stage   = IrShaderStage;

/**
 * @brief Internal address tag for immutable values without an associated pointer.
 */
inline constexpr Word kDirectValue = UINT32_MAX;

/**
 * @brief Owns the sections and resolution tables for one translation on one thread.
 */
struct Module {
    /**
     * @brief Program borrowed until assembly completes.
     */
    const Program& program_;

    /**
     * @brief Monotonic storage borrowed from the calling stack for this translation only.
     */
    std::pmr::memory_resource* arena_;

    /**
     * @brief Selects the header version, interface list and storage classes for the whole module.
     */
    Word version_ = kSpirv10;

    /**
     * @brief Required low-numbered capabilities keyed by their SPIR-V enumeration.
     */
    std::uint64_t capabilities_ = 0;

    /**
     * @brief Bit set for each required storage capability starting at StorageBuffer16BitAccess.
     */
    Word storage16_ = 0;
    /**
     * @brief Storage class capabilities for packed byte members.
     */
    Word storage8_ = 0;

    /**
     * @brief Stage features collected while lowering the entry point and its callees.
     */
    bool ray_nv_            = false;
    bool ray_motion_        = false;
    bool ray_position_      = false;
    bool ray_cull_          = false;
    bool ray_query_         = false;
    bool query_position_    = false;
    bool primitive_culling_ = false;
    bool demote_            = false;
    bool terminate_         = false;

    /**
     * @brief Mesh dialect, additional stage capabilities and inferred builtin array extents.
     */
    bool mesh_nv_       = false;
    bool draw_index_    = false;
    bool view_index_    = false;
    bool shading_rate_  = false;
    bool viewport_mask_ = false;
    Word clip_size_     = 0;
    Word cull_size_     = 0;
    Word viewport_size_ = 0;

    /**
     * @brief Canonical input pointers shared by aliased ray built-ins.
     */
    std::pmr::vector<std::pair<Word, Word>> ray_inputs_{arena_};

    /**
     * @brief Scalar and vector IDs indexed by basic domain and lane count.
     */
    Word numeric_[Word(Basic::EbtBool) + 1][5]{};

    /**
     * @brief Next free result ID, which becomes the module bound.
     */
    Word next_ = 1;

    /**
     * @brief Entry function and optional GLSL.std.450 import IDs.
     */
    Word main_ = 0;
    Word math_ = 0;

    /**
     * @brief Entry interface IDs and execution modes accumulated during lowering.
     */
    Words interfaces_{arena_};

    /**
     * @brief Allocated only for shaders with explicit transform feedback captures.
     */
    std::pmr::vector<FeedbackRange> feedback_{arena_};
    Words                           modes_{arena_};

    /**
     * @brief Decorations, interned definitions, global variables and completed functions.
     */
    Words annotations_{arena_};
    Words definitions_{arena_};
    Words globals_{arena_};
    Words functions_{arena_};

    /**
     * @brief Current function locals precede all executable instructions in the first block.
     */
    Words locals_{arena_};
    Words body_{arena_};

    /**
     * @brief Zero denotes a terminated basic block.
     */
    Word label_ = 0;

    /**
     * @brief Innermost loop merge and continue labels, zero outside loops.
     */
    Word break_    = 0;
    Word continue_ = 0;

    /**
     * @brief Open-addressed fingerprints and one-based offsets into definitions_.
     * A zero offset means unused. The power-of-two table grows before it becomes full.
     */
    std::pmr::vector<std::pair<Word, Word>> declarations_{arena_};
    std::size_t                             declaration_count_ = 0;

    /**
     * @brief Definition nodes mapped to IDs before any function body is visited.
     */
    std::pmr::unordered_map<const IrAggregate*, Word> callees_{arena_};

    /**
     * @brief Resolver identities mapped to pointer IDs and inherited storage classes.
     */
    std::pmr::unordered_map<long long, std::pair<Word, Word>> variables_{arena_};
};

/**
 * @brief Stops emission at a source location.
 * @param node Offending semantic node.
 * @param message Reason for rejecting this construct.
 * @throws Codegen::Diagnostic Always, with owned source coordinates.
 */
[[noreturn]] void Reject(const IrNode& node, const std::string& message);

/**
 * @brief Reads a required semantic edge, resolving shared occurrences.
 * @param node Parent node.
 * @param role Required edge.
 * @return Borrowed operand.
 * @throws Codegen::Diagnostic If the edge is absent.
 */
const IrNode& Child(const IrNode& node, Role role);

/**
 * @brief Reads a resolved expression type.
 * @param node Expression node.
 * @return Borrowed type.
 * @throws Codegen::Diagnostic For an untyped statement.
 */
const IrType& Type(const IrNode& node);

/**
 * @brief Encodes a variable-length instruction in logical word order.
 * @param section Destination section.
 * @param opcode Core instruction number.
 * @param prefix Fixed prefix operands.
 * @param tail Remaining operands.
 * @throws Codegen::Diagnostic If the word count overflows its field.
 */
void Append(
    Words&                      section,
    Word                        opcode,
    std::initializer_list<Word> prefix,
    std::span<const Word>       tail);

/**
 * @brief Appends an instruction with a fixed operand list.
 * @param section Destination section.
 * @param opcode Core instruction number.
 * @param operands Operands in specification order.
 */
void Emit(Words& section, Word opcode, std::initializer_list<Word> operands);

/**
 * @brief Interns a type or constant by its instruction and operands.
 * @param module Translation state.
 * @param opcode Type or constant opcode.
 * @param type Zero for types, otherwise the constant type ID.
 * @param operands Type parameters or constant payload.
 * @return Unique result ID.
 */
Word Intern(Module& module, Word opcode, Word type, std::span<const Word> operands);

/**
 * @brief Interns a fixed-arity type declaration.
 * @param module Translation state.
 * @param opcode Type instruction.
 * @param operands Type parameters.
 * @return Shared type ID.
 */
Word Declare(Module& module, Word opcode, std::initializer_list<Word> operands);

/**
 * @brief Writes a typed instruction into the current basic block.
 * @param module Translation state.
 * @param opcode Instruction opcode.
 * @param type Result type ID.
 * @param operands Value IDs or immediate operands.
 * @return Fresh result ID.
 */
Word Result(Module& module, Word opcode, Word type, std::span<const Word> operands);

/**
 * @brief Emits a fixed-arity value operation.
 * @param module Translation state.
 * @param opcode Core opcode.
 * @param type Result type ID.
 * @param operands Instruction operands.
 * @return Fresh result ID.
 */
Word Value(Module& module, Word opcode, Word type, std::initializer_list<Word> operands);

/**
 * @brief Assembles a Vulkan SPIR-V module in logical layout order.
 * @param module Finished translation state.
 * @param output Caller storage reused after all fallible encoding steps.
 */
void Assemble(const Module& module, std::vector<Word>& output);

/**
 * @brief Packs a name with a trailing zero and word padding.
 * @param module Translation workspace.
 * @param name ASCII string.
 * @return Owned literal words.
 */
Words StringWords(const Module& module, std::string_view name);

}

#endif
