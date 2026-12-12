/**
 * @file program.cc
 * @brief Implements zero-allocation lookups over a borrowed shader AST.
 */

#include "program.h"
#include "program-semantic-checker.h"
#include "../ast/ir-aggregate.h"
#include "../ast/ir-symbol.h"

namespace GLSL {

/**
 * @brief Borrows the final tree and its optional source bytes.
 * @param root Mutable or immutable root borrowed from its owner.
 * @param source Optional preprocessed bytes for GetText.
 * @param stage Stage selected at compile time.
 * @param source_name Optional fallback filename for validation diagnostics.
 * @param version Effective language version, or zero if unavailable.
 * @param essl Whether the program uses GLSL ES.
 * @param target Client environment used for resource validation.
 * @param directives Borrowed preprocessing metadata retained alongside the tree.
 */
Program::Program(
    const IrNode*      root,
    std::string_view   source,
    IrShaderStage      stage,
    std::string_view   source_name,
    int                version,
    bool               essl,
    GLSLTarget         target,
    const IrAggregate* directives) noexcept
    : root_(root),
      source_(source),
      source_name_(source_name),
      stage_(stage),
      version_(version),
      essl_(version != 0 && essl),
      target_(target),
      directives_(directives) {
}

/**
 * @brief Forwards single-stage validation to the semantic checker.
 * @return First semantic error, if any.
 */
std::optional<ProgramDiagnostic> Program::CheckSemantics() const {
    return ProgramSemanticChecker::CheckSemantics(*this);
}

/**
 * @brief Forwards graphics pipeline validation to the semantic checker.
 * @param programs Borrowed program views.
 * @param count Number of views.
 * @return First semantic or link error, if any.
 */
std::optional<ProgramDiagnostic> Program::CheckLink(const Program* programs, std::size_t count) {
    return ProgramSemanticChecker::CheckLink(programs, count);
}

/**
 * @brief Forwards a shader list without copying the views.
 * @param programs Shader stages to validate.
 * @return First semantic or link error, if any.
 */
std::optional<ProgramDiagnostic> Program::CheckLink(std::initializer_list<Program> programs) {
    return CheckLink(programs.begin(), programs.size());
}

/**
 * @brief Starts an allocation-free scan of the translation unit.
 * @return Iterator at the first exposed declaration.
 */
DeclarationIterator Program::begin() const noexcept {
    const auto* root = root_ == nullptr ? nullptr : root_->As<IrAggregate>();
    if (root != nullptr && root->syntax_ == IrSyntaxKind::TRANSLATION_UNIT) {
        return DeclarationIterator(root->GetChild());
    }
    return {};
}

/**
 * @brief Marks the end of the top-level declarations.
 * @return Sentinel iterator.
 */
DeclarationIterator Program::end() const noexcept {
    return {};
}

/**
 * @brief Returns the first matching function definition, skipping prototypes.
 * @param name Exact source spelling.
 * @return Borrowed function view or an empty record.
 */
Declaration Program::FindFunction(std::string_view name) const noexcept {
    return FindDeclaration(Declaration::Kind::FUNCTION, name);
}

/**
 * @brief Reads the first matching declaration header in source order.
 * @param kind Required semantic category.
 * @param name Exact name.
 * @return Borrowed declaration or an empty view.
 */
Declaration Program::FindDeclaration(Declaration::Kind kind, std::string_view name) const noexcept {
    for (const auto declaration : *this) {
        if (declaration.GetKind() == kind && declaration.GetName() == name) {
            return declaration;
        }
    }
    return {};
}

/**
 * @brief Finds a top-level binding without scanning local declarations.
 * @param name Exact source spelling of a nonanonymous binding.
 * @return Borrowed symbol or null.
 */
const IrSymbol* Program::FindGlobal(std::string_view name) const noexcept {
    if (name.empty()) {
        return nullptr;
    }
    for (const auto declaration : *this) {
        if (const auto* symbol = declaration.GetSymbol();
            symbol != nullptr && symbol->name_ == name) {
            return symbol;
        }
    }
    return nullptr;
}

/**
 * @brief Bounds checks the byte span before borrowing the source fragment.
 * @param node Node with a physical offset and length.
 * @return Borrowed source fragment.
 */
std::string_view Program::GetText(const IrNode& node) const noexcept {
    const auto offset = node.span_.offset_;
    const auto size   = node.span_.length_;
    if (offset > source_.size() || size > source_.size() - offset) {
        return {};
    }
    return source_.substr(offset, size);
}

}
