/**
 * @file sp-builtin-block-redeclaration.cc
 * @brief Resolves the differences between source declarations and built-in block layouts.
 */

#include "sp-state.h"
#include <algorithm>

namespace GLSL {

/**
 * @brief Maps explicitly redeclared fields onto the original built-in interface indices.
 * @param block Parsed built-in block whose member slots and qualifiers are updated.
 * @param named Whether the declaration introduces a named interface instance.
 */
void ParserState::ResolveBuiltinBlockRedeclaration(IrAggregate& block, bool named) {
    using I             = BuiltinInterfaceKind;
    using Q             = IrStorageQualifier;
    const auto& name    = block.name_;
    auto&       type    = block.type_;
    const auto  storage = type.qualifier_.storage_;
    I           kind;
    if (name == "gl_PerVertex") {
        kind = storage == Q::EvqVaryingIn && !type.qualifier_.layout_passthrough_ ? I::VERTEX_INPUT
               : named                                                            ? I::VERTEX_OUTPUT
                       : I::UNNAMED_VERTEX_OUTPUT;
    } else if (name == "gl_PerFragment") {
        kind = I::UNNAMED_FRAGMENT_INPUT;
    } else if (name == "gl_MeshPerVertexNV") {
        kind = I::MESH_VERTEX_OUTPUT;
    } else if (name == "gl_MeshPerPrimitiveNV") {
        kind = I::MESH_PRIMITIVE_OUTPUT;
    } else if (name == "gl_MeshPerVertexEXT") {
        kind = I::MESH_VERTEX_OUTPUT_EXT;
    } else if (name == "gl_MeshPerPrimitiveEXT") {
        kind = I::MESH_PRIMITIVE_OUTPUT_EXT;
    } else {
        return;
    }

    auto&       written = *type.structure_;
    const auto& builtin = *BuiltinInterface(kind).structure_;
    if (!named) {
        written.reserve(std::max(written.size(), builtin.size()));
    }

    // Named blocks compact the selected members in their original order.
    // Anonymous blocks keep the original slots because their members are
    // addressed through independently visible bindings.
    std::size_t next   = 0;
    IrType*     hidden = nullptr;
    for (const auto& field : builtin) {
        const auto& original = *field.type_;
        const auto  begin    = written.begin() + next;
        const auto  declared = std::find_if(begin, written.end(), [&](const auto& entry) {
            return *entry.type_->field_name_ == *original.field_name_;
        });
        if (declared == written.end()) {
            if (!named) {
                if (hidden == nullptr) {
                    hidden = arena_.Make<IrType>();
                }
                written.insert(begin, IrTypeLocation{hidden, {}});
                ++next;
            }
            continue;
        }

        std::iter_swap(begin, declared);
        auto& member                = *written[next++].type_;
        member.qualifier_.built_in_ = original.qualifier_.built_in_;
        member.qualifier_.storage_  = original.qualifier_.storage_;
        member.qualifier_.precision_ = original.qualifier_.precision_;
    }
}

/**
 * @brief Applies a standalone array redeclaration to its original built-in block member.
 * @param symbol Declaration containing the written extent and storage direction.
 * @return Whether the unnamed interface block owns this declaration.
 */
bool ParserState::CompleteBuiltinInterfaceArray(IrSymbol& symbol) {
    using I          = BuiltinInterfaceKind;
    const auto& name = symbol.name_;
    if (name != "gl_ClipDistance" && name != "gl_CullDistance" && name != "gl_TexCoord") {
        return false;
    }

    const auto kind = UnnamedBuiltinInterface(name);
    if (kind == I::COUNT) {
        return false;
    }

    const auto& block    = BuiltinInterface(kind);
    const auto& declared = symbol.type_;
    if (declared.qualifier_.storage_ != block.qualifier_.storage_) {
        return false;
    }
    for (const auto& field : *block.structure_) {
        auto& member = *field.type_;
        if (member.field_name_ == nullptr || *member.field_name_ != name ||
            member.array_sizes_ == nullptr) {
            continue;
        }
        // The original descriptor is shared by accesses that came before
        // the redeclaration. Updating it also completes those access types.
        auto& shape                = *member.array_sizes_;
        shape.sizes_.front()       = declared.array_sizes_->sizes_.front();
        shape.implicit_array_size_ = 0;
        shape.implicitly_sized_    = false;
        shape.variably_indexed_    = false;
        symbol.type_               = member;
        return true;
    }
    return false;
}

}
