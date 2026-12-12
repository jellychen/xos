/**
 * @file program.h
 * @brief Presents a read-only view of shader declarations and source ranges.
 */

#ifndef GLSL_PROGRAM_H
#define GLSL_PROGRAM_H

#include "program-declaration-iterator.h"
#include "program-diagnostic.h"
#include "../common/glsl-target.h"
#include <cstddef>
#include <initializer_list>
#include <optional>
#include <string_view>

namespace GLSL {

class IrNode;

/**
 * @brief Exposes a parsed shader without copying its AST, names or types.
 *
 * The view expires when the owner recompiles or releases the AST. The optional
 * preprocessed source must share that lifetime. Read-only views may be used
 * concurrently while the underlying tree and source remain stable.
 */
class Program final {
public:

    /**
     * @brief Creates an empty view.
     */
    Program() noexcept = default;

    /**
     * @brief Borrows a translation unit and optional source backing its physical spans.
     * @param root AST root, or null for an empty view. Declaration lookup uses translation units.
     * @param source Original preprocessed bytes indexed by this AST.
     * @param stage Stage used to parse the tree, required for cross-stage validation.
     * @param source_name Optional borrowed name with the same lifetime as the source bytes.
     * @param version Effective GLSL or GLSL ES version, or zero when unavailable.
     * @param essl Whether the effective version belongs to GLSL ES.
     * @param target Client environment used for resource validation.
     * @param directives Borrowed preprocessing metadata retained alongside the tree.
     */
    explicit Program(
        const IrNode*      root,
        std::string_view   source      = {},
        IrShaderStage      stage       = IrShaderStage::EShLangCount,
        std::string_view   source_name = {},
        int                version     = 0,
        bool               essl        = false,
        GLSLTarget         target      = GLSL_TARGET_SOURCE,
        const IrAggregate* directives  = nullptr) noexcept;

    /**
     * @return Borrowed directive group or null if absent from the input view.
     */
    const IrAggregate* GetDirectives() const noexcept {
        return directives_;
    }

    /**
     * @return Client environment used when compiling this shader.
     */
    GLSLTarget GetTarget() const noexcept {
        return target_;
    }

    /**
     * @return True when the view has an AST root.
     */
    explicit operator bool() const noexcept {
        return root_ != nullptr;
    }

    /**
     * @return Borrowed AST root, or null for an empty view.
     */
    const IrNode* GetRoot() const noexcept {
        return root_;
    }

    /**
     * @return Shader stage used to compile the AST, or EShLangCount if unspecified.
     */
    IrShaderStage GetStage() const noexcept {
        return stage_;
    }

    /**
     * @return Effective GLSL or GLSL ES version used to parse the AST, or zero if unavailable.
     */
    int GetVersion() const noexcept {
        return version_;
    }

    /**
     * @return True when the program was parsed as GLSL ES.
     */
    bool IsEssl() const noexcept {
        return essl_;
    }

    /**
     * @return Borrowed input name supplied when creating the program, if any.
     */
    std::string_view GetSourceName() const noexcept {
        return source_name_;
    }

    /**
     * @brief Runs explicit semantic validation of this parsed shader.
     * @return First semantic error, or an empty optional when the checked rules pass.
     */
    [[nodiscard]] std::optional<ProgramDiagnostic> CheckSemantics() const;

    /**
     * @brief Validates a pipeline containing one complete program per stage.
     * @param programs Borrowed array of programs to check, in any order.
     * @param count Number of shader stages.
     * @return First semantic or link error, or an empty optional when the checked rules pass.
     */
    [[nodiscard]] static std::optional<ProgramDiagnostic> CheckLink(
        const Program* programs,
        std::size_t    count);

    /**
     * @brief Validates a pipeline supplied as a list of borrowed views.
     * @param programs One program per stage, in any order.
     * @return First semantic or link error, or an empty optional when the checked rules pass.
     */
    [[nodiscard]] static std::optional<ProgramDiagnostic> CheckLink(
        std::initializer_list<Program> programs);

    /**
     * @return Iterator over declarations in their source order.
     */
    DeclarationIterator begin() const noexcept;

    /**
     * @return End of the declaration sequence.
     */
    DeclarationIterator end() const noexcept;

    /**
     * @brief Finds the first definition with the requested source name.
     * @param name Exact function spelling. Iterate declarations to enumerate overloads.
     * @return Function definition, or an empty view.
     */
    Declaration FindFunction(std::string_view name) const noexcept;

    /**
     * @brief Finds the first named declaration of the requested kind.
     * @param kind Declaration category, such as STRUCTURE or INTERFACE_BLOCK.
     * @param name Exact declaration name.
     * @return Matching declaration, or an empty view.
     */
    Declaration FindDeclaration(Declaration::Kind kind, std::string_view name) const noexcept;

    /**
     * @brief Looks up a global variable or named interface block instance.
     * @param name Exact identifier.
     * @return Borrowed variable symbol or null.
     */
    const IrSymbol* FindGlobal(std::string_view name) const noexcept;

    /**
     * @brief Reads the physical preprocessed text spanned by an AST node.
     * @param node Node from the borrowed translation unit.
     * @return Matching byte range or an empty view if unavailable.
     */
    std::string_view GetText(const IrNode& node) const noexcept;

private:

    /**
     * @brief Borrowed tree root, or null for an empty view.
     */
    const IrNode* root_ = nullptr;

    /**
     * @brief Borrowed source used to resolve node spans.
     */
    std::string_view source_;

    /**
     * @brief Borrowed fallback filename for logical locations that carry only a source index.
     */
    std::string_view source_name_;

    /**
     * @brief Stage associated with this translation unit.
     */
    IrShaderStage stage_ = IrShaderStage::EShLangCount;

    /**
     * @brief Effective language version retained with the compiled shader.
     */
    int version_ = 0;

    /**
     * @brief Whether the effective language is GLSL ES.
     */
    bool essl_ = false;

    /**
     * @brief Resource and interface rules selected by the compiler.
     */
    GLSLTarget target_ = GLSL_TARGET_SOURCE;

    /**
     * @brief Source directive spans borrowed from the same parser as the tree.
     */
    const IrAggregate* directives_ = nullptr;
};

}

#endif
