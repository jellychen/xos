/**
 * @file sp-mesh-builtins.cc
 * @brief Binds EXT mesh index outputs and selects the task and mesh dispatch operations.
 */

#include "sp-state.h"

namespace GLSL {

/**
 * @brief Finds the index array semantic from its reserved source name.
 * @param name Source identifier to resolve.
 * @return Semantic for the EXT index array, or EbvNone for other identifiers.
 */
IrBuiltInVariable ParserState::MeshIndexBuiltin(std::string_view name) noexcept {
    using V = IrBuiltInVariable;
    if (name == "gl_PrimitivePointIndicesEXT") {
        return V::EbvPrimitivePointIndicesEXT;
    }
    if (name == "gl_PrimitiveLineIndicesEXT") {
        return V::EbvPrimitiveLineIndicesEXT;
    }
    return name == "gl_PrimitiveTriangleIndicesEXT" ? V::EbvPrimitiveTriangleIndicesEXT
                                                    : V::EbvNone;
}

/**
 * @brief Resolves stage-specific mesh dispatch calls with unsigned scalar operands.
 * @param call Parsed call with the source operands in order.
 * @param first First operand node.
 * @param extensions Active numeric conversion rules.
 * @return Whether the call was resolved to an EXT mesh builtin.
 */
bool ParserState::ResolveMeshBuiltin(
    IrAggregate&     call,
    const IrNode&    first,
    ParserExtensions extensions) {
    using B = IrBasicType;
    using O = IrOperatorKind;
    using S = IrShaderStage;
    if (language_version_ < (essl_ ? 320 : 450)) {
        return false;
    }
    const bool mesh = stage_ == S::EShLangMesh && call.name_ == "SetMeshOutputsEXT";
    const bool task = stage_ == S::EShLangTask && call.name_ == "EmitMeshTasksEXT";
    if (!mesh && !task) {
        return false;
    }

    const unsigned count   = mesh ? 2 : 3;
    const auto*    operand = &first;
    bool           convert = false;
    for (unsigned i = 0; i < count; ++i) {
        if (operand == nullptr) {
            return false;
        }
        const auto& type = static_cast<const IrTyped&>(*operand->GetTarget()).type_;
        if (type.array_sizes_ != nullptr || type.type_parameters_ != nullptr ||
            type.vector_size_ != 1 || type.vector1_ || type.matrix_cols_ != 0 ||
            (type.basic_type_ != B::EbtUint &&
             !CanPromoteNumeric(type.basic_type_, B::EbtUint, extensions))) {
            return false;
        }
        convert |= type.basic_type_ != B::EbtUint;
        operand = operand->GetSibling();
    }
    if (operand != nullptr) {
        return false;
    }

    if (convert) {
        constexpr B types[] = {B::EbtUint, B::EbtUint, B::EbtUint};
        ConvertCallArguments(call, types, count, extensions);
    }
    call.op_               = mesh ? O::EOpSetMeshOutputsEXT : O::EOpEmitMeshTasksEXT;
    call.type_.basic_type_ = B::EbtVoid;
    return true;
}

}
