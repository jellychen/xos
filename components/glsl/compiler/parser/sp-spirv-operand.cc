/**
 * @file sp-spirv-operand.cc
 * @brief Parses SPIR-V intrinsic requirement lists and keyed operands.
 */

#include "sp-state.h"

namespace GLSL {

/**
 * @brief Preserves a requirement value list or a scalar operand from intrinsic syntax.
 * @return Arena-owned operand with an exact source span.
 */
IrTyped* ParserState::ParseSpirvOperand() {
    using K = LexTokenKind;
    if (Kind() == K::LEFT_BRACKET) {
        const auto depth = Enter();
        auto*      list  = Aggregate(Take(), IrSyntaxKind::INITIALIZER_LIST);
        do {
            Attach(*list, ParseSpirvOperand());
        } while (Match(K::COMMA));
        Require(K::RIGHT_BRACKET);
        Finish(*list);
        return list;
    }

    if (Kind() == K::IDENTIFIER && NextKind() == K::ASSIGN) {
        const auto depth      = Enter();
        auto*      name       = Symbol(Take());
        const auto assignment = Take();
        auto*      operand    = ParseSpirvOperand();
        return Binary(assignment, IrOperatorKind::EOpAssign, *name, *operand);
    }

    if (NamesType(current_) && NextKind() != K::LEFT_PAREN) {
        return ParseTypeSpecifier(false);
    }

    return ParseAssignment();
}

/**
 * @brief Extracts an instruction set, opcode and optional type operands from GLSL syntax.
 * @param syntax Parsed instruction or type specifier with its operand expressions.
 * @param instruction Destination for the opcode and instruction set.
 * @param type Optional destination for positional operands defining a SPIR-V type.
 */
void ParserState::DecodeSpirvInstruction(
    const IrAggregate&  syntax,
    IrSpirvInstruction& instruction,
    IrSpirvType*        type) {
    // Type qualifiers precede the operands on a type node. Keyed operands
    // specify the instruction or module requirements; positional operands
    // contribute to the identity of a SPIR-V type.
    for (const auto* operand = syntax.GetChild(); operand != nullptr;
         operand             = operand->GetSibling()) {
        if (const auto* key = operand->As<IrBinary>();
            key != nullptr && key->op_ == IrOperatorKind::EOpAssign) {
            const auto* name  = key->GetChildTarget(IrChildRole::LEFT)->As<IrSymbol>();
            const auto* value = key->GetChildTarget(IrChildRole::RIGHT)->As<IrConstantUnion>();
            if (name == nullptr || value == nullptr || value->const_array_.Size() != 1) {
                AddSpirvRequirements(*key);
                continue;
            }

            const auto& scalar = value->const_array_[0].GetValue();
            if (name->name_ == "id") {
                if (const auto* id = std::get_if<int>(&scalar); id != nullptr) {
                    instruction.id_ = *id;
                }
            } else if (name->name_ == "set") {
                if (const auto* set = std::get_if<const std::string*>(&scalar);
                    set != nullptr && *set != nullptr) {
                    instruction.set_ = **set;
                }
            }
        } else if (type != nullptr) {
            if (const auto* constant = operand->As<IrConstantUnion>(); constant != nullptr) {
                type->type_params_.emplace_back(constant);
            } else if (const auto* argument = operand->As<IrAggregate>();
                       argument != nullptr && argument->syntax_ == IrSyntaxKind::TYPE_SPECIFIER) {
                type->type_params_.emplace_back(&argument->type_);
            }
        }
    }
}

}
