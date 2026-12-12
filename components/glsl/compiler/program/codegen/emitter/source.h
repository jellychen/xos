/**
 * @file source.h
 * @brief Coordinates independent textual backends over the typed frontend.
 */

#ifndef XOS_GLSL_EMITTER_SOURCE_H
#define XOS_GLSL_EMITTER_SOURCE_H

#include "../../../ast/ir-nodes.h"
#include "../codegen.h"
#include "../../program.h"

#include <array>
#include <string_view>
#include <utility>
#include <vector>

namespace XOS::Glsl::Detail::Source {

using GLSL::Codegen;
using GLSL::Declaration;
using GLSL::IrAggregate;
using GLSL::IrBasicType;
using GLSL::IrBinary;
using GLSL::IrBranch;
using GLSL::IrChildRole;
using GLSL::IrConstantUnion;
using GLSL::IrConstantValue;
using GLSL::IrLayoutPacking;
using GLSL::IrLoop;
using GLSL::IrNode;
using GLSL::IrOperatorKind;
using GLSL::IrPrecisionQualifier;
using GLSL::IrQualifier;
using GLSL::IrSamplerDim;
using GLSL::IrSelection;
using GLSL::IrShaderStage;
using GLSL::IrStorageQualifier;
using GLSL::IrSymbol;
using GLSL::IrSyntaxKind;
using GLSL::IrType;
using GLSL::IrTyped;
using GLSL::IrUnary;
using GLSL::Program;

using Stage   = IrShaderStage;
using Basic   = IrBasicType;
using Storage = IrStorageQualifier;
using Role    = IrChildRole;
using Syntax  = IrSyntaxKind;
using Op      = IrOperatorKind;

/**
 * @brief Selects the spelling, interface ABI and feature checks of a source language.
 */
enum class Target {
    /**
     * @brief Desktop OpenGL.
     */
    GLSL,

    /**
     * @brief Embedded OpenGL.
     */
    ESSL,

    /**
     * @brief Direct3D Shader Model 5.
     */
    HLSL,

    /**
     * @brief Metal shading language.
     */
    MSL
};

/**
 * @brief Holds a single call's borrowed program, target policy and append-only output.
 */
struct Writer {
    /**
     * @brief The AST remains valid throughout this call.
     */
    const Program& program_;

    /**
     * @brief Requested language and numeric version.
     */
    Target   target_;
    unsigned version_;

    /**
     * @brief Unpublished source, committed only after the last function succeeds.
     */
    std::string text_{};

    /**
     * @brief Indentation depth measured in four-space units.
     */
    unsigned depth_ = 0;

    /**
     * @brief Prefix padding that separates generated temporaries from source symbols.
     */
    std::size_t copy_padding_ = 0;

    /**
     * @brief Offset for HLSL branch insertion and next unique temporary number.
     */
    std::size_t statement_ = std::string::npos;
    unsigned    temporary_ = 0;

    /**
     * @brief Whether the current function owns the stage parameters and result.
     */
    bool entry_ = false;

    /**
     * @brief Owning functions and parser-generated copy-out temporaries.
     * Empty for calls without implicit output conversions.
     */
    std::vector<std::pair<const IrNode*, const IrSymbol*>> copies_;

    /**
     * @brief Whether an explicit desktop compatibility profile was preserved.
     */
    bool compatibility_ = false;

    /**
     * @brief Whether the generated entry takes a record or returns one.
     */
    bool input_  = false;
    bool output_ = false;

    /**
     * @brief Referenced implicit system variables indexed by their canonical spelling.
     */
    std::array<const IrSymbol*, 16> builtins_{};

    /**
     * @brief Number of occupied slots in the system interface.
     */
    unsigned builtin_count_ = 0;

    /**
     * @brief Local workgroup dimensions in x, y, z order.
     */
    std::array<unsigned, 3> group_size_ = {1, 1, 1};
};

/**
 * @brief Identifies GLSL dialects with ordinary global interface declarations.
 * @param writer Current translation.
 * @return True for desktop or embedded GLSL.
 */
bool IsGlsl(const Writer& writer) noexcept;

/**
 * @brief Checks whether interface variables need attribute and varying spellings.
 * @param writer Current translation.
 * @return True before desktop 130 or ES 300.
 */
bool IsLegacy(const Writer& writer) noexcept;

/**
 * @brief Rejects a construct without publishing incomplete text.
 * @param node Source node.
 * @param message Human-readable constraint.
 * @throws Codegen::Diagnostic Always, with the AST location.
 */
[[noreturn]] void Fail(const IrNode& node, const std::string& message);

/**
 * @brief Resolves one required semantic child.
 * @param node Parent node.
 * @param role Required edge.
 * @return Borrowed child.
 * @throws Codegen::Diagnostic If the edge is absent.
 */
const IrNode& Operand(const IrNode& node, Role role);

/**
 * @brief Returns the type retained on a semantic expression.
 * @param node Typed AST node.
 * @return Borrowed type.
 * @throws Codegen::Diagnostic If a statement is used as a value.
 */
const IrType& TypeOf(const IrNode& node);

/**
 * @brief Appends indentation without allocating a temporary string.
 * @param writer Current translation.
 */
void Indent(Writer& writer);

/**
 * @brief Appends an integer in decimal using stack storage.
 * @param writer Current translation.
 * @param number Signed value including resolver identities.
 */
void Number(Writer& writer, long long number);

/**
 * @brief Checks the AST and dispatches interface and statement lowering.
 * @param program Borrowed typed program.
 * @param target Requested source language.
 * @param version Resolved target version.
 * @param source Caller-owned result preserved on failure.
 * @param diagnostic Optional owned failure report.
 * @return True after committing a complete translation.
 * @throws std::bad_alloc If output allocation fails.
 */
bool Translate(
    const Program&       program,
    Target               target,
    unsigned             version,
    std::string&         source,
    Codegen::Diagnostic* diagnostic);

}

#endif
