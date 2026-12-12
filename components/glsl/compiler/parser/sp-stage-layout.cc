/**
 * @file sp-stage-layout.cc
 * @brief Resolves arrayed shader interfaces using the active stage layout.
 */

#include "sp-state.h"
#include "sp-constant-value.h"
#include <limits>

namespace GLSL {

namespace {

/**
 * @brief Compares a written stage layout name with its canonical lowercase form.
 * @param written Identifier from the source.
 * @param canonical Lowercase language spelling.
 * @return Whether the stage layout names agree.
 */
bool SameLayout(std::string_view written, std::string_view canonical) noexcept {
    if (written.size() != canonical.size()) {
        return false;
    }
    for (std::size_t i = 0; i < written.size(); ++i) {
        const char c = written[i];
        if ((c >= 'A' && c <= 'Z' ? c + ('a' - 'A') : c) != canonical[i]) {
            return false;
        }
    }
    return true;
}

/**
 * @brief Maps geometry input primitive names to their number of incoming vertices.
 * @param name Source spelling of a stage layout.
 * @return Primitive width, or zero for another kind of qualifier.
 */
unsigned PrimitiveSize(std::string_view name) noexcept {
    constexpr std::pair<std::string_view, unsigned> primitives[] = {
        {             "points", 1},
        {              "lines", 2},
        {    "lines_adjacency", 4},
        {          "triangles", 3},
        {"triangles_adjacency", 6},
    };
    for (const auto& [spelling, vertices] : primitives) {
        if (SameLayout(name, spelling)) {
            return vertices;
        }
    }
    return 0;
}

}

/**
 * @brief Applies standalone stage layout to array extents and workgroup dimensions.
 * @param type Standalone storage qualifier and its retained layout items.
 */
void ParserState::RememberStageLayout(const IrAggregate& type) {
    using S             = IrShaderStage;
    using Q             = IrStorageQualifier;
    const auto storage  = type.type_.qualifier_.storage_;
    const bool geometry = stage_ == S::EShLangGeometry && storage == Q::EvqVaryingIn;
    const bool control  = stage_ == S::EShLangTessControl && storage == Q::EvqVaryingOut;
    const bool mesh     = stage_ == S::EShLangMesh && storage == Q::EvqVaryingOut;
    const bool workgroup =
        storage == Q::EvqVaryingIn &&
        (stage_ == S::EShLangCompute || stage_ == S::EShLangTask || stage_ == S::EShLangMesh);
    if (!geometry && !control && !mesh && !workgroup) {
        return;
    }

    std::array<unsigned, 3> sizes{};
    for (auto* entry = type.GetChild(); entry != nullptr; entry = entry->GetSibling()) {
        const auto* layout = entry->As<IrAggregate>();
        if (layout == nullptr || layout->name_ != "layout") {
            continue;
        }

        for (auto* item = layout->GetChild(); item != nullptr; item = item->GetSibling()) {
            if (geometry) {
                if (const auto* name = item->As<IrSymbol>(); name != nullptr) {
                    if (const auto vertices = PrimitiveSize(name->name_); vertices != 0) {
                        sizes[0] = vertices;
                    }
                }
            } else if (const auto* value = item->As<IrBinary>(); value != nullptr) {
                const auto* name = value->GetChildTarget(IrChildRole::LEFT)->As<IrSymbol>();
                if (name == nullptr) {
                    continue;
                }
                const auto* extent =
                    static_cast<const IrTyped*>(value->GetChildTarget(IrChildRole::RIGHT));
                if (workgroup) {
                    constexpr std::string_view dimensions[] = {
                        "local_size_x", "local_size_y", "local_size_z"};
                    constexpr std::string_view specializations[] = {
                        "local_size_x_id", "local_size_y_id", "local_size_z_id"};
                    for (unsigned i = 0; i < workgroup_size_.size(); ++i) {
                        unsigned number = 0;
                        if (SameLayout(name->name_, dimensions[i]) &&
                            SpUnsignedLiteral(extent, number)) {
                            if (number == 0) {
                                Fail("Workgroup dimensions must be positive");
                            }
                            workgroup_size_[i]  = number;
                            workgroup_values_   = nullptr;
                            workgroup_declared_ = true;
                        } else if (SameLayout(name->name_, specializations[i])) {
                            workgroup_specialized_ = true;
                        }
                    }
                } else if (SameLayout(name->name_, mesh ? "max_vertices" : "vertices")) {
                    SpUnsignedLiteral(extent, sizes[0]);
                } else if (mesh && SameLayout(name->name_, "max_primitives")) {
                    SpUnsignedLiteral(extent, sizes[1]);
                }
            } else if (mesh) {
                if (const auto* primitive = item->As<IrSymbol>(); primitive != nullptr) {
                    if (const auto width = PrimitiveSize(primitive->name_); width != 0) {
                        mesh_primitive_width_ = width;
                    }
                }
            }
        }
    }

    if (mesh && mesh_primitive_width_ != 0) {
        const auto primitives = sizes[1] == 0 ? stage_array_sizes_[1] : sizes[1];
        if (primitives <= std::numeric_limits<unsigned>::max() / mesh_primitive_width_) {
            sizes[2] = primitives * mesh_primitive_width_;
        }
    }
    for (unsigned slot = 0; slot < sizes.size(); ++slot) {
        const auto size = sizes[slot];
        if (size == 0) {
            continue;
        }
        stage_array_sizes_[slot] = size;
        if (auto* waiting = stage_arrays_[slot]; waiting != nullptr) {
            for (auto* array : *waiting) {
                array->sizes_.front().size_ = size;
                array->implicitly_sized_    = false;
            }
            waiting->clear();
        }
    }
}

/**
 * @brief Builds gl_WorkGroupSize from the fixed or specialization-controlled input layout.
 * @param name Source token naming the built-in.
 * @return The typed built-in expression, or null when there is no active size.
 */
IrTyped* ParserState::ResolveWorkgroupSize(const ParserToken& name) {
    if (!workgroup_declared_ && !workgroup_specialized_) {
        return nullptr;
    }

    if (workgroup_values_ == nullptr) {
        const IrConstant values[] = {
            IrConstant(workgroup_size_[0]),
            IrConstant(workgroup_size_[1]),
            IrConstant(workgroup_size_[2])};
        workgroup_values_ = arena_.Copy(values, workgroup_size_.size());
    }
    const IrConstantArray values(workgroup_values_, workgroup_size_.size());
    if (workgroup_specialized_) {
        auto* symbol                            = Symbol(name);
        symbol->type_.qualifier_.spec_constant_ = true;
        symbol->const_array_                    = values;
        return symbol;
    }

    IrType type;
    type.basic_type_           = IrBasicType::EbtUint;
    type.vector_size_          = 3;
    type.qualifier_.storage_   = IrStorageQualifier::EvqConst;
    type.qualifier_.precision_ = essl_ || target_ >= GLSL_TARGET_VULKAN_1_0
                                     ? IrPrecisionQualifier::EpqHigh
                                     : IrPrecisionQualifier::EpqNone;
    type.qualifier_.built_in_  = IrBuiltInVariable::EbvWorkGroupSize;
    auto* constant             = arena_.MakeConstant(type, values);
    Locate(*constant, name);
    return constant;
}

/**
 * @brief Applies a known array size or defers it on the same shape used by symbol references.
 * @param type Arrayed interface declaration or other explicitly arrayed object.
 */
void ParserState::ResolveStageArray(IrType& type) {
    using S     = IrShaderStage;
    using Q     = IrStorageQualifier;
    using V     = IrBuiltInVariable;
    auto& array = *type.array_sizes_;
    if (type.qualifier_.per_view_nv_ && type.qualifier_.storage_ == Q::EvqVaryingOut &&
        type.basic_type_ != IrBasicType::EbtBlock) {
        ResolveMeshViewArray(type, false);
    }
    if (array.sizes_.empty() || array.sizes_.front().size_ != 0 ||
        array.sizes_.front().node_ != nullptr || type.qualifier_.patch_) {
        return;
    }

    const auto storage = type.qualifier_.storage_;
    unsigned   size    = 0;
    if (storage == Q::EvqVaryingIn &&
        (stage_ == S::EShLangTessControl || stage_ == S::EShLangTessEvaluation)) {
        size = static_cast<unsigned>(ResourceValue("gl_MaxPatchVertices"));
    } else if (
        stage_ == S::EShLangFragment && storage == Q::EvqVaryingIn &&
        (type.qualifier_.pervertex_nv_ || type.qualifier_.pervertex_ext_)) {
        size = 3;
    } else if (
        (stage_ == S::EShLangGeometry && storage == Q::EvqVaryingIn) ||
        (stage_ == S::EShLangTessControl && storage == Q::EvqVaryingOut) ||
        (stage_ == S::EShLangMesh && storage == Q::EvqVaryingOut &&
         !type.qualifier_.per_task_nv_)) {
        const auto builtin         = type.qualifier_.built_in_;
        const bool primitive_index = builtin == V::EbvPrimitivePointIndicesEXT ||
                                     builtin == V::EbvPrimitiveLineIndicesEXT ||
                                     builtin == V::EbvPrimitiveTriangleIndicesEXT;
        const auto slot =
            builtin == V::EbvPrimitiveIndicesNV ? 2u
            : stage_ == S::EShLangMesh && (type.qualifier_.per_primitive_nv_ || primitive_index)
                ? 1u
                : 0u;
        size = stage_array_sizes_[slot];
        if (size == 0) {
            auto*& waiting = stage_arrays_[slot];
            if (waiting == nullptr) {
                waiting = arena_.Make<std::pmr::vector<IrArraySizes*>>(arena_.Resource());
            }
            waiting->push_back(&array);
        }
    }
    if (size != 0) {
        array.sizes_.front().size_ = size;
        array.implicitly_sized_    = false;
    }
}

/**
 * @brief Sizes the implicit view dimension of a per-view mesh output.
 * @param type Array type to update using the configured mesh resource limit.
 * @param member Whether the view dimension is directly on a block member.
 */
void ParserState::ResolveMeshViewArray(IrType& type, bool member) const noexcept {
    auto*             shape = type.array_sizes_;
    const std::size_t slot  = member ? 0 : 1;
    if (stage_ != IrShaderStage::EShLangMesh || shape == nullptr || shape->sizes_.size() <= slot) {
        return;
    }
    auto& dimension = shape->sizes_[slot];
    if (dimension.size_ != 0 || dimension.node_ != nullptr) {
        return;
    }
    dimension.size_ = static_cast<unsigned>(ResourceValue("gl_MaxMeshViewCountNV"));
    if (member) {
        shape->implicitly_sized_ = false;
    }
}

}
