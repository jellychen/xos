/**
 * @file sp-spirv-qualifier.cc
 * @brief Builds semantic SPIR-V qualifiers and shader-level metadata from parsed operands.
 */

#include "sp-state.h"
#include <type_traits>

namespace GLSL {

namespace {

/**
 * @brief Reads the scalar payload from one parsed operand occurrence.
 * @param operand Constant operand entry.
 * @return Borrowed scalar operand, or null for a different expression.
 */
const IrConstantValue* Scalar(const IrNode& operand) noexcept {
    const auto* constant = operand.As<IrConstantUnion>();
    return constant != nullptr && constant->const_array_.Size() == 1
               ? &constant->const_array_[0].GetValue()
               : nullptr;
}

/**
 * @brief Replaces the operand list for a decoration or execution mode.
 * @param table Arena-owned table keyed by the SPIR-V enumerant.
 * @param id Enumerant of the parsed declaration.
 * @param operand First operand after the enumerant, or null for an empty list.
 */
template <class Table>
void StoreOperands(Table& table, int id, const IrNode* operand) {
    using Value  = typename Table::mapped_type::value_type;
    auto& values = table[id];
    values.clear();
    for (; operand != nullptr; operand = operand->GetSibling()) {
        if constexpr (std::is_same_v<Value, const IrTyped*>) {
            values.push_back(static_cast<const IrTyped*>(operand->GetTarget()));
        } else {
            values.push_back(operand->As<IrConstantUnion>());
        }
    }
}

}

/**
 * @brief Allocates module-level SPIR-V metadata on first use.
 * @return Metadata shared by all declarations in the current translation unit.
 */
IrSpirvModule& ParserState::SpirvModule() {
    if (spirv_module_ == nullptr) {
        spirv_module_ = arena_.Make<IrSpirvModule>(arena_.Resource());
    }
    return *spirv_module_;
}

/**
 * @brief Adds the named extension or capability list to the module's requirements.
 * @param key Named operand and its source list.
 */
void ParserState::AddSpirvRequirements(const IrBinary& key) {
    const auto* list = key.GetChildTarget(IrChildRole::RIGHT)->As<IrAggregate>();
    if (list == nullptr || list->syntax_ != IrSyntaxKind::INITIALIZER_LIST) {
        return;
    }

    const auto* name         = key.GetChildTarget(IrChildRole::LEFT)->As<IrSymbol>();
    auto&       requirements = SpirvModule().requirements_;
    for (const auto* entry = list->GetChild(); entry != nullptr; entry = entry->GetSibling()) {
        const auto* value = Scalar(*entry);
        if (name->name_ == "extensions") {
            const auto* str = value == nullptr ? nullptr : std::get_if<const std::string*>(value);
            if (str != nullptr && *str != nullptr) {
                requirements.extensions_.insert(**str);
            }
        } else if (name->name_ == "capabilities") {
            const auto* id = value == nullptr ? nullptr : std::get_if<int>(value);
            if (id != nullptr) {
                requirements.capabilities_.insert(*id);
            }
        }
    }
}

/**
 * @brief Applies an instruction, execution mode, storage class or decoration.
 * @param kind Source keyword identifying the qualifier.
 * @param syntax Parsed operand list, including optional module requirements.
 * @param owner Declaration or type that receives the qualifier metadata.
 */
void ParserState::ApplySpirvQualifier(
    LexTokenKind       kind,
    const IrAggregate& syntax,
    IrAggregate&       owner) {
    using K = LexTokenKind;
    switch (kind) {
    case K::KW_SPIRV_INSTRUCTION:       DecodeSpirvInstruction(syntax, owner.spirv_inst_); return;
    case K::KW_SPIRV_EXECUTION_MODE:
    case K::KW_SPIRV_EXECUTION_MODE_ID:
    case K::KW_SPIRV_STORAGE_CLASS:
    case K::KW_SPIRV_DECORATE:
    case K::KW_SPIRV_DECORATE_ID:
    case K::KW_SPIRV_DECORATE_STRING:   break;
    default:                            return;
    }

    // Optional requirement lists precede the enumerant. Only the remaining
    // siblings encode operands for that specific decoration or mode.
    const auto* entry = syntax.GetChild();
    for (; entry != nullptr; entry = entry->GetSibling()) {
        const auto* key = entry->As<IrBinary>();
        if (key == nullptr || key->op_ != IrOperatorKind::EOpAssign) {
            break;
        }
        AddSpirvRequirements(*key);
    }
    const auto* value = entry == nullptr ? nullptr : Scalar(*entry);
    const auto* id    = value == nullptr ? nullptr : std::get_if<int>(value);
    if (id == nullptr) {
        return;
    }

    const auto* tail      = entry->GetSibling();
    auto&       qualifier = owner.type_.qualifier_;
    switch (kind) {
    case K::KW_SPIRV_STORAGE_CLASS:
        qualifier.storage_             = IrStorageQualifier::EvqSpirvStorageClass;
        qualifier.spirv_storage_class_ = *id;
        return;
    case K::KW_SPIRV_EXECUTION_MODE:
        StoreOperands(SpirvModule().execution_modes_.modes_, *id, tail);
        return;
    case K::KW_SPIRV_EXECUTION_MODE_ID:
        StoreOperands(SpirvModule().execution_modes_.mode_ids_, *id, tail);
        return;
    default: break;
    }

    auto*& decorate = qualifier.spirv_decorate_;
    if (decorate == nullptr) {
        decorate = arena_.Make<IrSpirvDecorate>(arena_.Resource());
    }
    switch (kind) {
    case K::KW_SPIRV_DECORATE:        StoreOperands(decorate->decorates_, *id, tail); break;
    case K::KW_SPIRV_DECORATE_ID:     StoreOperands(decorate->decorate_ids_, *id, tail); break;
    case K::KW_SPIRV_DECORATE_STRING: StoreOperands(decorate->decorate_strings_, *id, tail); break;
    default:                          break;
    }
}

}
