/**
 * @file mesh.cc
 * @brief Resolves mesh interface arrays and per-primitive built-in decorations.
 */

#include "mesh.h"
#include "../../literals.h"
#include "variables.h"

#include <algorithm>

namespace XOS::Glsl::Detail {

using BuiltinKind = GLSL::IrBuiltInVariable;

/**
 * @brief Identifies a per-vertex or per-primitive mesh block.
 * @param name Resolved symbol spelling.
 * @return True for both the NV and EXT mesh interfaces.
 */
bool IsMeshBlock(std::string_view name) noexcept {
    return name == Text::kGlMeshVerticesEXT || name == Text::kGlMeshPrimitivesEXT ||
           name == Text::kGlMeshVerticesNV || name == Text::kGlMeshPrimitivesNV;
}

/**
 * @brief Collects implicit array bounds before any mesh interface type is emitted.
 * @param module Translation state.
 * @param node Current source occurrence.
 * @param depth Current syntax nesting.
 * @throws Codegen::Diagnostic For an unsupported dynamic unsized array or excessive nesting.
 */
void InspectMesh(Module& module, const IrNode& node, unsigned depth) {
    if (depth >= 256) {
        Reject(node, Message::kInterfaceQualifier);
    }
    if (const auto* symbol = node.As<IrSymbol>()) {
        const auto& name = symbol->name_;
        module.mesh_nv_ |= name == Text::kPerPrimitiveNV || name == Text::kGlMeshVerticesNV ||
                           name == Text::kGlMeshPrimitivesNV ||
                           name == Text::kGlPrimitiveIndicesNV || name == Text::kGlPrimitiveCountNV;
    }
    if (const auto* binary = node.As<IrBinary>()) {
        if (binary->op_ == Op::EOpIndexDirectStruct) {
            if (binary->type_.qualifier_.per_view_nv_) {
                Reject(node, Message::kInterfaceQualifier);
            }
            module.shading_rate_ |=
                binary->type_.qualifier_.built_in_ == BuiltinKind::EbvPrimitiveShadingRateKHR;
        }
        if (binary->op_ == Op::EOpIndexDirect || binary->op_ == Op::EOpIndexIndirect) {
            const auto& type     = Type(Child(node, Role::LEFT));
            const auto  semantic = type.qualifier_.built_in_;
            Word*       extent   = semantic == BuiltinKind::EbvClipDistance   ? &module.clip_size_
                                   : semantic == BuiltinKind::EbvCullDistance ? &module.cull_size_
                                   : semantic == BuiltinKind::EbvViewportMaskNV ? &module.viewport_size_
                                                                                : nullptr;
            if (extent && type.array_sizes_ && !type.array_sizes_->sizes_.empty()) {
                const auto size  = type.array_sizes_->sizes_[0].size_;
                const auto count = size ? size : Index(Child(node, Role::RIGHT)) + 1;
                *extent          = std::max(*extent, count);
            }
        }
    }
    for (auto* entry = node.GetChild(); entry; entry = entry->GetSibling()) {
        if (const auto* child = entry->GetTarget()) {
            InspectMesh(module, *child, depth + 1);
        }
    }
}

/**
 * @brief Encodes supported mesh members in their original AST order.
 * @param module Translation state with resolved extents.
 * @param symbol Mesh output symbol.
 * @return Pointer to the block array.
 * @throws Codegen::Diagnostic For unsupported field types or unresolved dimensions.
 */
Word MeshBlock(Module& module, const IrSymbol& symbol) {
    const auto& type = symbol.type_;
    if (!type.structure_ || !type.array_sizes_ || type.array_sizes_->sizes_.size() != 1 ||
        !type.array_sizes_->sizes_[0].size_) {
        Reject(symbol, Message::kPerVertexSize);
    }
    const bool primitive =
        symbol.name_ == Text::kGlMeshPrimitivesEXT || symbol.name_ == Text::kGlMeshPrimitivesNV;
    const Word block = module.next_++;
    Words      fields{module.arena_};
    fields.reserve(type.structure_->size());
    for (const auto& field : *type.structure_) {
        if (!field.type_) {
            Reject(symbol, Message::kFieldType);
        }
        const auto& member  = *field.type_;
        Word        builtin = 0;
        Word        length  = 0;
        switch (member.qualifier_.built_in_) {
        case BuiltinKind::EbvPosition:  builtin = kBuiltInPosition; break;
        case BuiltinKind::EbvPointSize: builtin = kBuiltInPointSize; break;
        case BuiltinKind::EbvClipDistance:
            builtin = kBuiltInClipDistance;
            length  = module.clip_size_;
            break;
        case BuiltinKind::EbvCullDistance:
            builtin = kBuiltInCullDistance;
            length  = module.cull_size_;
            break;
        case BuiltinKind::EbvPrimitiveId:      builtin = kBuiltInPrimitiveId; break;
        case BuiltinKind::EbvLayer:            builtin = kBuiltInLayer; break;
        case BuiltinKind::EbvViewportIndex:    builtin = kBuiltInViewportIndex; break;
        case BuiltinKind::EbvCullPrimitiveEXT: builtin = kBuiltInCullPrimitiveEXT; break;
        case BuiltinKind::EbvPrimitiveShadingRateKHR:
            if (!module.shading_rate_) {
                continue;
            }
            builtin = kBuiltInPrimitiveShadingRateKHR;
            break;
        case BuiltinKind::EbvViewportMaskNV:
            builtin = kBuiltInViewportMaskNV;
            length  = module.viewport_size_;
            break;
        default:
            if (member.qualifier_.per_view_nv_) {
                continue;
            }
            Reject(symbol, Message::kFieldType);
        }
        Word value = 0;
        if (member.array_sizes_) {
            const auto& dimensions = member.array_sizes_->sizes_;
            if (dimensions.size() != 1) {
                Reject(symbol, Message::kArraySize);
            }
            if (dimensions[0].size_) {
                length = dimensions[0].size_;
            }
            if (!length && (builtin != kBuiltInClipDistance || !module.cull_size_)) {
                continue;
            }
            module.viewport_mask_ |= builtin == kBuiltInViewportMaskNV;
            if (builtin == kBuiltInClipDistance || builtin == kBuiltInCullDistance) {
                module.capabilities_ |= 1ull
                                        << (builtin == kBuiltInClipDistance
                                                ? kCapabilityClipDistance
                                                : kCapabilityCullDistance);
            }
            const auto element = Numeric(module, member.basic_type_, member.vector_size_, symbol);
            value              = Declare(
                module,
                kOpTypeArray,
                {element, Literal(module, Basic::EbtUint, std::max(length, 1u), symbol)});
        } else {
            value = TypeId(module, member, symbol);
        }
        const Word index = Word(fields.size());
        Emit(module.annotations_, kOpMemberDecorate, {block, index, kDecorationBuiltIn, builtin});
        if (primitive) {
            Emit(
                module.annotations_, kOpMemberDecorate, {block, index, kDecorationPerPrimitiveEXT});
        }
        fields.push_back(value);
    }
    Append(module.definitions_, kOpTypeStruct, {block}, fields);
    Emit(module.annotations_, kOpDecorate, {block, kDecorationBlock});
    const auto size = Literal(module, Basic::EbtUint, type.array_sizes_->sizes_[0].size_, symbol);
    return Variable(module, symbol, Declare(module, kOpTypeArray, {block, size}), kStorageOutput);
}

}
