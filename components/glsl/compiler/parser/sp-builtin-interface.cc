/**
 * @file sp-builtin-interface.cc
 * @brief Builds the implicit per-vertex and compatibility-profile fragment interfaces.
 */

#include "sp-state.h"
#include <algorithm>

namespace GLSL {

/**
 * @brief Tests whether the module's invariant-output pragma applies to a built-in varying.
 * @param name Candidate built-in spelling.
 * @return Whether the built-in output inherits invariant qualification.
 */
bool ParserState::InvariantBuiltin(std::string_view name) const noexcept {
    if (spirv_module_ == nullptr || !spirv_module_->invariant_outputs_) {
        return false;
    }
    constexpr std::string_view outputs[] = {
        "gl_Position",       "gl_PointSize",      "gl_ClipDistance",        "gl_CullDistance",
        "gl_TessLevelOuter", "gl_TessLevelInner", "gl_PrimitiveID",         "gl_Layer",
        "gl_ViewportIndex",  "gl_FragDepth",      "gl_SampleMask",          "gl_ClipVertex",
        "gl_FrontColor",     "gl_BackColor",      "gl_FrontSecondaryColor", "gl_BackSecondaryColor",
        "gl_TexCoord",       "gl_FogFragCoord",   "gl_FragColor",           "gl_FragData",
    };
    return std::find(std::begin(outputs), std::end(outputs), name) != std::end(outputs);
}

/**
 * @brief Keeps the effective qualifier of an implicit built-in for later uses.
 * @param name Exact spelling borrowed from a standalone precise declaration.
 */
void ParserState::RememberPreciseBuiltin(std::string_view name) {
    if (precise_builtins_ == nullptr) {
        precise_builtins_ = arena_.Make<std::pmr::vector<std::string_view>>(arena_.Resource());
    }
    if (!PreciseBuiltin(name)) {
        precise_builtins_->push_back(name);
    }
}

/**
 * @brief Looks up the explicit precise qualification without constructing a name.
 * @param name Exact source spelling.
 * @return Whether the declaration applies to this occurrence.
 */
bool ParserState::PreciseBuiltin(std::string_view name) const noexcept {
    return precise_builtins_ != nullptr &&
           std::find(precise_builtins_->begin(), precise_builtins_->end(), name) !=
               precise_builtins_->end();
}

/**
 * @brief Creates an interface and its ordered fields once per translation unit.
 * @param kind Selects the declared direction and shape.
 * @return Shared type of the interface instance.
 */
const IrType& ParserState::BuiltinInterface(BuiltinInterfaceKind kind) {
    using B      = IrBasicType;
    using I      = BuiltinInterfaceKind;
    using Q      = IrStorageQualifier;
    using V      = IrBuiltInVariable;
    using P      = IrPrecisionQualifier;
    auto*& block = builtin_interfaces_[static_cast<std::size_t>(kind)];
    if (block != nullptr) {
        return *block;
    }

    const bool fragment = kind == I::UNNAMED_FRAGMENT_INPUT;
    const bool ext_mesh = kind == I::MESH_VERTEX_OUTPUT_EXT || kind == I::MESH_PRIMITIVE_OUTPUT_EXT;
    const bool mesh_vertex = kind == I::MESH_VERTEX_OUTPUT || kind == I::MESH_VERTEX_OUTPUT_EXT;
    const bool mesh_primitive =
        kind == I::MESH_PRIMITIVE_OUTPUT || kind == I::MESH_PRIMITIVE_OUTPUT_EXT;
    const bool mesh   = mesh_vertex || mesh_primitive;
    const bool named  = mesh || kind == I::VERTEX_INPUT || kind == I::VERTEX_OUTPUT;
    const bool output = mesh || kind == I::VERTEX_OUTPUT || kind == I::UNNAMED_VERTEX_OUTPUT;
    const bool compatibility_members =
        !mesh && legacy_desktop_ &&
        (named || stage_ == IrShaderStage::EShLangVertex || language_version_ >= 400);
    const auto storage = output ? Q::EvqVaryingOut : Q::EvqVaryingIn;
    auto*      fields  = arena_.Make<std::pmr::vector<IrTypeLocation>>(arena_.Resource());
    fields->reserve(
        ext_mesh                ? (mesh_vertex ? 4 : 5)
        : mesh                  ? 7
        : fragment              ? 4
        : essl_                 ? 2
        : compatibility_members ? 13
                                : 6);
    const auto add_field = [&](const char* name,
                               unsigned    width,
                               V           builtin,
                               unsigned    dimensions = 0,
                               bool        per_view   = false,
                               B           basic      = B::EbtFloat) {
        auto* field                = arena_.Make<IrType>();
        field->basic_type_         = basic;
        field->vector_size_        = width;
        field->qualifier_.storage_ = storage;
        if (!named && output) {
            switch (builtin) {
            case V::EbvPosition:   field->qualifier_.storage_ = Q::EvqPosition; break;
            case V::EbvPointSize:  field->qualifier_.storage_ = Q::EvqPointSize; break;
            case V::EbvClipVertex: field->qualifier_.storage_ = Q::EvqClipVertex; break;
            default:               break;
            }
        }
        field->qualifier_.precision_        = essl_ ? P::EpqHigh : P::EpqNone;
        field->qualifier_.built_in_         = builtin;
        field->qualifier_.invariant_        = !named && output && InvariantBuiltin(name);
        field->qualifier_.per_view_nv_      = per_view;
        field->qualifier_.per_primitive_nv_ = mesh_primitive;
        field->field_name_                  = arena_.Make<std::string>(name);
        if (dimensions != 0) {
            const auto views =
                per_view ? static_cast<unsigned>(ResourceValue("gl_MaxMeshViewCountNV")) : 0;
            field->array_sizes_ = MakeBuiltinArray(views);
            if (dimensions == 2) {
                field->array_sizes_->sizes_.push_back({});
            }
        }
        fields->push_back({field, {}});
    };

    // Field ordinals are used in direct structure indices.
    if (mesh_primitive) {
        add_field("gl_PrimitiveID", 1, V::EbvPrimitiveId, 0, false, B::EbtInt);
        add_field("gl_Layer", 1, V::EbvLayer, 0, false, B::EbtInt);
        add_field("gl_ViewportIndex", 1, V::EbvViewportIndex, 0, false, B::EbtInt);
        if (ext_mesh) {
            add_field("gl_CullPrimitiveEXT", 1, V::EbvCullPrimitiveEXT, 0, false, B::EbtBool);
            add_field(
                "gl_PrimitiveShadingRateEXT",
                1,
                V::EbvPrimitiveShadingRateKHR,
                0,
                false,
                B::EbtInt);
        } else {
            add_field("gl_ViewportMask", 1, V::EbvViewportMaskNV, 1, false, B::EbtInt);
            add_field("gl_LayerPerViewNV", 1, V::EbvLayerPerViewNV, 1, true, B::EbtInt);
            add_field(
                "gl_ViewportMaskPerViewNV", 1, V::EbvViewportMaskPerViewNV, 2, true, B::EbtInt);
        }
    } else if (fragment) {
        add_field("gl_FogFragCoord", 1, V::EbvFogFragCoord);
        add_field("gl_TexCoord", 4, V::EbvTexCoord, true);
        add_field("gl_Color", 4, V::EbvColor);
        add_field("gl_SecondaryColor", 4, V::EbvSecondaryColor);
    } else {
        add_field("gl_Position", 4, V::EbvPosition);
        add_field("gl_PointSize", 1, V::EbvPointSize);
    }

    if (!fragment && !mesh_primitive && (!essl_ || mesh_vertex)) {
        add_field("gl_ClipDistance", 1, V::EbvClipDistance, true);
        if (compatibility_members) {
            add_field("gl_ClipVertex", 4, V::EbvClipVertex);
            add_field("gl_FrontColor", 4, V::EbvFrontColor);
            add_field("gl_BackColor", 4, V::EbvBackColor);
            add_field("gl_FrontSecondaryColor", 4, V::EbvFrontSecondaryColor);
            add_field("gl_BackSecondaryColor", 4, V::EbvBackSecondaryColor);
            add_field("gl_TexCoord", 4, V::EbvTexCoord, true);
            add_field("gl_FogFragCoord", 1, V::EbvFogFragCoord);
        }
        if (mesh_vertex || language_version_ >= 450) {
            add_field("gl_CullDistance", 1, V::EbvCullDistance, true);
        }
        if (mesh_vertex && !ext_mesh) {
            add_field("gl_PositionPerViewNV", 4, V::EbvPositionPerViewNV, 1, true);
            add_field("gl_ClipDistancePerViewNV", 1, V::EbvClipDistancePerViewNV, 2, true);
            add_field("gl_CullDistancePerViewNV", 1, V::EbvCullDistancePerViewNV, 2, true);
        } else if (kind == I::VERTEX_INPUT && language_version_ >= 450) {
            add_field("gl_SecondaryPositionNV", 4, V::EbvSecondaryPositionNV);
            add_field("gl_PositionPerViewNV", 4, V::EbvPositionPerViewNV, 1);
        } else if (
            kind == I::VERTEX_OUTPUT && stage_ == IrShaderStage::EShLangTessControl &&
            language_version_ >= 430) {
            add_field("gl_ViewportMask", 1, V::EbvViewportMaskNV, 1, false, B::EbtInt);
            if (language_version_ >= 450) {
                add_field("gl_SecondaryPositionNV", 4, V::EbvSecondaryPositionNV);
                add_field(
                    "gl_SecondaryViewportMaskNV",
                    1,
                    V::EbvSecondaryViewportMaskNV,
                    1,
                    false,
                    B::EbtInt);
                add_field("gl_PositionPerViewNV", 4, V::EbvPositionPerViewNV, 1);
                add_field(
                    "gl_ViewportMaskPerViewNV",
                    1,
                    V::EbvViewportMaskPerViewNV,
                    1,
                    false,
                    B::EbtInt);
            }
        }
    }

    block                      = arena_.Make<IrType>();
    block->basic_type_         = B::EbtBlock;
    block->qualifier_.storage_ = storage;
    block->type_name_          = arena_.Make<std::string>(
        mesh_primitive ? (ext_mesh ? "gl_MeshPerPrimitiveEXT" : "gl_MeshPerPrimitiveNV")
        : mesh_vertex  ? (ext_mesh ? "gl_MeshPerVertexEXT" : "gl_MeshPerVertexNV")
        : fragment     ? "gl_PerFragment"
                       : "gl_PerVertex");
    block->qualifier_.per_primitive_nv_ = mesh_primitive;
    block->structure_                   = fields;
    if (named) {
        block->array_sizes_ = MakeBuiltinArray(0);
        ResolveStageArray(*block);
    }
    return *block;
}

/**
 * @brief Finds built-in fields directly exposed by the current stage and profile.
 * @param name Borrowed spelling of that field.
 * @return The owning interface kind, or COUNT for any other name.
 */
BuiltinInterfaceKind ParserState::UnnamedBuiltinInterface(std::string_view name) const noexcept {
    using I = BuiltinInterfaceKind;
    using S = IrShaderStage;
    if (essl_ || language_version_ < 150) {
        return I::COUNT;
    }

    const bool fragment = stage_ == S::EShLangFragment;
    if (fragment) {
        if (!legacy_desktop_ || (name != "gl_FogFragCoord" && name != "gl_TexCoord" &&
                                 name != "gl_Color" && name != "gl_SecondaryColor")) {
            return I::COUNT;
        }
    } else {
        const bool vertex = stage_ == S::EShLangVertex;
        if (!vertex && stage_ != S::EShLangGeometry && stage_ != S::EShLangTessEvaluation) {
            return I::COUNT;
        }
        if (name != "gl_ClipDistance" && !(name == "gl_CullDistance" && language_version_ >= 450) &&
            (!legacy_desktop_ || (!vertex && language_version_ < 400) ||
             (name != "gl_ClipVertex" && name != "gl_FrontColor" && name != "gl_BackColor" &&
              name != "gl_FrontSecondaryColor" && name != "gl_BackSecondaryColor" &&
              name != "gl_TexCoord" && name != "gl_FogFragCoord"))) {
            return I::COUNT;
        }
    }
    return fragment ? I::UNNAMED_FRAGMENT_INPUT : I::UNNAMED_VERTEX_OUTPUT;
}

/**
 * @brief Builds a member access through the stage's unnamed interface instance.
 * @param token Source token naming a field.
 * @param name Borrowed spelling of that field.
 * @return Typed direct field access for a recognized block member.
 */
IrTyped* ParserState::ResolveBuiltinInterfaceMember(
    const ParserToken& token,
    std::string_view   name) {
    using I         = BuiltinInterfaceKind;
    const auto kind = UnnamedBuiltinInterface(name);
    if (kind == I::COUNT) {
        return nullptr;
    }
    auto* receiver   = arena_.Make<IrSymbol>();
    receiver->type_  = BuiltinInterface(kind);
    receiver->id_    = kind == I::UNNAMED_FRAGMENT_INPUT ? -8199 : -8198;
    receiver->stage_ = stage_;
    Locate(*receiver, token);
    auto* access = ResolveMember(token, token, *receiver, true);
    if (kind == I::UNNAMED_VERTEX_OUTPUT) {
        access->type_.qualifier_.invariant_ |= InvariantBuiltin(name);
    }
    access->type_.qualifier_.no_contraction_ |= PreciseBuiltin(name);
    return access;
}

}
