/**
 * @file sp-builtin-variable.cc
 * @brief Types stage variables supplied by the GLSL and ESSL environment.
 */

#include "sp-state.h"
#include <algorithm>
#include <iterator>

namespace GLSL {

/**
 * @brief Creates a single-dimensional built-in array with optional implicit sizing.
 * @param extent Explicit dimension, or zero when determined by the stage or shader.
 * @return Arena-owned array shape.
 */
IrArraySizes* ParserState::MakeBuiltinArray(unsigned extent) {
    auto* array = arena_.Make<IrArraySizes>(arena_.Resource());
    array->sizes_.push_back({extent, nullptr});
    array->implicitly_sized_ = extent == 0;
    return array;
}

/**
 * @brief Resolves a fragment shading-rate flag to the published integer bit.
 * @param token Source occurrence of the flag name.
 * @param name Exact flag spelling.
 * @return Constant flag value, or null when unavailable.
 */
IrConstantUnion* ParserState::ResolveShadingRateConstant(
    const ParserToken& token,
    std::string_view   name) {
    if (language_version_ < (essl_ ? 310 : 450)) {
        return nullptr;
    }

    constexpr std::string_view flags[] = {
        "gl_ShadingRateFlag2VerticalPixelsEXT",
        "gl_ShadingRateFlag4VerticalPixelsEXT",
        "gl_ShadingRateFlag2HorizontalPixelsEXT",
        "gl_ShadingRateFlag4HorizontalPixelsEXT",
    };
    const auto* flag = std::find(std::begin(flags), std::end(flags), name);
    if (flag == std::end(flags)) {
        return nullptr;
    }

    IrType type;
    type.basic_type_           = IrBasicType::EbtInt;
    type.qualifier_.storage_   = IrStorageQualifier::EvqConst;
    type.qualifier_.precision_ = essl_ || target_ >= GLSL_TARGET_VULKAN_1_0
                                     ? IrPrecisionQualifier::EpqHigh
                                     : IrPrecisionQualifier::EpqNone;
    auto* result = arena_.MakeConstant(type, IrConstant(1 << (flag - std::begin(flags))));
    Locate(*result, token);
    return result;
}

/**
 * @brief Makes stage variables available for swizzle, assignment and overload resolution.
 * @param symbol Identifier without a corresponding source declaration.
 */
void ParserState::ResolveBuiltinVariable(IrSymbol& symbol) {
    using S         = IrShaderStage;
    using B         = IrBasicType;
    using Q         = IrStorageQualifier;
    using V         = IrBuiltInVariable;
    using P         = IrPrecisionQualifier;
    auto&      type = symbol.type_;
    const auto set  = [&](B basic, unsigned width, Q storage, V builtin) {
        type.basic_type_          = basic;
        type.vector_size_         = width;
        type.qualifier_.storage_  = storage;
        type.qualifier_.built_in_ = builtin;
        symbol.id_                = -1 - static_cast<long long>(builtin);
    };
    const auto set_array = [&](std::size_t slot, unsigned extent) {
        auto*& array = builtin_arrays_[slot];
        if (array == nullptr) {
            array = MakeBuiltinArray(extent);
        }
        type.array_sizes_ = array;
    };

    if (symbol.name_ == "gl_DepthRange") {
        ResolveBuiltinStructUniform(symbol);
        return;
    }

    const auto name = std::string_view(symbol.name_);
    if (name == "gl_ViewID_OVR" && language_version_ >= 300 &&
        (stage_ == S::EShLangVertex || stage_ == S::EShLangFragment)) {
        set(B::EbtUint, 1, Q::EvqVaryingIn, V::EbvViewIndex);
        type.qualifier_.precision_ = P::EpqHigh;
        type.qualifier_.flat_      = stage_ == S::EShLangFragment;
        return;
    }
    if (((stage_ >= S::EShLangRayGen && stage_ <= S::EShLangCallable) ||
         name.substr(0, 10) == "gl_HitKind") &&
        ResolveRayVariable(symbol)) {
        return;
    }
    if ((name.substr(0, 11) == "gl_Subgroup" || name.substr(0, 11) == "gl_SubGroup" ||
         name == "gl_NumSubgroups" ||
         (name.size() >= 7 && (name.substr(0, 7) == "gl_Warp" || name.substr(0, 5) == "gl_SM") &&
          name.substr(name.size() - 2) == "NV") ||
         (name.size() >= 10 && (name.substr(0, 7) == "gl_Core" || name.substr(0, 7) == "gl_Warp") &&
          name.substr(name.size() - 3) == "ARM")) &&
        ResolveSubgroupVariable(symbol)) {
        return;
    }

    if (legacy_desktop_) {
        constexpr std::string_view matrices[] = {
            "gl_ModelViewMatrix",
            "gl_ModelViewMatrixInverse",
            "gl_ModelViewMatrixInverseTranspose",
            "gl_ModelViewMatrixTranspose",
            "gl_ModelViewProjectionMatrix",
            "gl_ModelViewProjectionMatrixInverse",
            "gl_ModelViewProjectionMatrixInverseTranspose",
            "gl_ModelViewProjectionMatrixTranspose",
            "gl_NormalMatrix",
            "gl_ProjectionMatrix",
            "gl_ProjectionMatrixInverse",
            "gl_ProjectionMatrixInverseTranspose",
            "gl_ProjectionMatrixTranspose",
        };
        const auto* matrix = std::lower_bound(
            std::begin(matrices), std::end(matrices), std::string_view(symbol.name_));
        if (matrix != std::end(matrices) && *matrix == symbol.name_) {
            set(B::EbtFloat, 0, Q::EvqUniform, V::EbvNone);
            type.matrix_cols_ = type.matrix_rows_ = *matrix == "gl_NormalMatrix" ? 3 : 4;
            symbol.id_                            = -4096 - (matrix - std::begin(matrices));
            return;
        }
        if (ResolveLegacyUniformArray(symbol)) {
            return;
        }
        if (ResolveBuiltinStructUniform(symbol)) {
            return;
        }
    }

    const bool control    = stage_ == S::EShLangTessControl;
    const bool evaluation = stage_ == S::EShLangTessEvaluation;
    const bool geometry   = stage_ == S::EShLangGeometry;
    if (((control || evaluation || geometry) && name == "gl_in") || (control && name == "gl_out")) {
        const bool output = name == "gl_out";
        type              = BuiltinInterface(
            output ? BuiltinInterfaceKind::VERTEX_OUTPUT : BuiltinInterfaceKind::VERTEX_INPUT);
        symbol.id_ = output ? -8194 : -8193;
        return;
    }

    if ((control || geometry) && symbol.name_ == "gl_InvocationID") {
        set(B::EbtInt, 1, Q::EvqVaryingIn, V::EbvInvocationId);
        type.qualifier_.precision_ = essl_ ? P::EpqHigh : P::EpqNone;
        return;
    }

    if (control || evaluation) {
        if (name == "gl_PatchVerticesIn") {
            set(B::EbtInt, 1, Q::EvqVaryingIn, V::EbvPatchVertices);
        } else if (name == "gl_TessLevelOuter" || name == "gl_TessLevelInner") {
            const bool outer = name == "gl_TessLevelOuter";
            set(B::EbtFloat,
                1,
                control ? Q::EvqVaryingOut : Q::EvqVaryingIn,
                outer ? V::EbvTessLevelOuter : V::EbvTessLevelInner);
            type.qualifier_.patch_ = true;
            set_array(outer ? 1 : 2, outer ? 4 : 2);
        } else if (evaluation && name == "gl_TessCoord") {
            set(B::EbtFloat, 3, Q::EvqVaryingIn, V::EbvTessCoord);
        }
        if (type.basic_type_ != B::EbtVoid) {
            type.qualifier_.precision_ = essl_ ? P::EpqHigh : P::EpqNone;
            return;
        }
    }

    const bool fragment = stage_ == S::EShLangFragment;
    const bool compute  = stage_ == S::EShLangCompute;
    const bool mesh     = stage_ == S::EShLangMesh;
    const bool task     = stage_ == S::EShLangTask;
    if (mesh && language_version_ >= (essl_ ? 320 : 450)) {
        if (name == "gl_MeshVerticesEXT" || name == "gl_MeshPrimitivesEXT") {
            const bool vertex = name == "gl_MeshVerticesEXT";
            type              = BuiltinInterface(
                vertex ? BuiltinInterfaceKind::MESH_VERTEX_OUTPUT_EXT
                       : BuiltinInterfaceKind::MESH_PRIMITIVE_OUTPUT_EXT);
            symbol.id_ = vertex ? -8202 : -8203;
            return;
        }
        if (const auto builtin = MeshIndexBuiltin(name); builtin != V::EbvNone) {
            const unsigned width = builtin == V::EbvPrimitivePointIndicesEXT  ? 1u
                                   : builtin == V::EbvPrimitiveLineIndicesEXT ? 2u
                                                                              : 3u;
            set(B::EbtUint, width, Q::EvqVaryingOut, builtin);
            const auto slot      = 12u + width;
            const bool first_use = builtin_arrays_[slot] == nullptr;
            set_array(slot, 0);
            if (first_use) {
                ResolveStageArray(type);
            }
            return;
        }
    }
    if (!essl_ && language_version_ >= 450 && (mesh || task)) {
        if (name == "gl_DrawIDARB" || (language_version_ >= 460 && name == "gl_DrawID")) {
            set(B::EbtInt, 1, Q::EvqVaryingIn, V::EbvDrawId);
            return;
        }
        if (mesh && (name == "gl_MeshVerticesNV" || name == "gl_MeshPrimitivesNV")) {
            const bool vertex = name == "gl_MeshVerticesNV";
            type              = BuiltinInterface(
                vertex ? BuiltinInterfaceKind::MESH_VERTEX_OUTPUT
                       : BuiltinInterfaceKind::MESH_PRIMITIVE_OUTPUT);
            symbol.id_ = vertex ? -8200 : -8201;
            return;
        }
        if (task && name == "gl_TaskCountNV") {
            set(B::EbtUint, 1, Q::EvqVaryingOut, V::EbvTaskCountNV);
            return;
        }
        if (name == "gl_MeshViewCountNV" || name == "gl_MeshViewIndicesNV") {
            const bool indices = name == "gl_MeshViewIndicesNV";
            set(B::EbtUint,
                1,
                Q::EvqVaryingIn,
                indices ? V::EbvMeshViewIndicesNV : V::EbvMeshViewCountNV);
            if (indices) {
                set_array(7, 4);
            }
            return;
        }
        if (mesh && (name == "gl_PrimitiveCountNV" || name == "gl_PrimitiveIndicesNV")) {
            const bool indices = name == "gl_PrimitiveIndicesNV";
            set(B::EbtUint,
                1,
                Q::EvqVaryingOut,
                indices ? V::EbvPrimitiveIndicesNV : V::EbvPrimitiveCountNV);
            if (indices) {
                const bool first_use = builtin_arrays_[8] == nullptr;
                set_array(8, 0);
                if (first_use) {
                    ResolveStageArray(type);
                }
            }
            return;
        }
    }
    if (!essl_ && (stage_ == S::EShLangVertex || geometry || evaluation)) {
        if (name == "gl_ViewportMask" && language_version_ >= 430) {
            set(B::EbtInt, 1, Q::EvqVaryingOut, V::EbvViewportMaskNV);
            set_array(9, 0);
            return;
        }
        if (language_version_ >= 450) {
            if (name == "gl_SecondaryViewportMaskNV") {
                set(B::EbtInt, 1, Q::EvqVaryingOut, V::EbvSecondaryViewportMaskNV);
                set_array(10, 0);
                return;
            }
            if (name == "gl_ViewportMaskPerViewNV") {
                set(B::EbtInt, 1, Q::EvqVaryingOut, V::EbvViewportMaskPerViewNV);
                set_array(11, 0);
                return;
            }
            if (name == "gl_SecondaryPositionNV") {
                set(B::EbtFloat, 4, Q::EvqVaryingOut, V::EbvSecondaryPositionNV);
                return;
            }
            if (name == "gl_PositionPerViewNV") {
                set(B::EbtFloat, 4, Q::EvqVaryingOut, V::EbvPositionPerViewNV);
                set_array(12, 0);
                return;
            }
        }
    }
    if ((name == "gl_DeviceIndex" || name == "gl_ViewIndex") &&
        ((stage_ < S::EShLangRayGen && (name == "gl_DeviceIndex" || !compute) &&
          language_version_ >= (essl_ ? 310 : 140)) ||
         (!essl_ && language_version_ >= 450 && (mesh || (task && name == "gl_DeviceIndex"))))) {
        set(B::EbtInt,
            1,
            Q::EvqVaryingIn,
            name == "gl_DeviceIndex" ? V::EbvDeviceIndex : V::EbvViewIndex);
        type.qualifier_.precision_ = mesh && name == "gl_ViewIndex" ? P::EpqNone : P::EpqHigh;
        type.qualifier_.flat_      = fragment;
        return;
    }
    if (name == "gl_PrimitiveShadingRateEXT" && (stage_ == S::EShLangVertex || geometry) &&
        language_version_ >= (essl_ ? 310 : 450)) {
        set(B::EbtInt, 1, Q::EvqVaryingOut, V::EbvPrimitiveShadingRateKHR);
        type.qualifier_.precision_ = P::EpqHigh;
        return;
    }
    if ((fragment || compute) && name.substr(0, 7) == "gl_Tile" &&
        language_version_ >= (essl_ ? 310 : 460)) {
        if (name == "gl_TileOffsetQCOM") {
            set(B::EbtUint, 2, Q::EvqVaryingIn, V::EbvTileOffsetQCOM);
        } else if (name == "gl_TileDimensionQCOM") {
            set(B::EbtUint, 3, Q::EvqVaryingIn, V::EbvTileDimensionQCOM);
        } else if (name == "gl_TileApronSizeQCOM") {
            set(B::EbtUint, 2, Q::EvqVaryingIn, V::EbvTileApronSizeQCOM);
        }
        if (type.basic_type_ != B::EbtVoid) {
            type.qualifier_.precision_ = P::EpqHigh;
            type.qualifier_.flat_      = fragment;
            return;
        }
    }
    if (!essl_ && name == "gl_ClipDistance" && language_version_ >= 130 &&
        (fragment || (stage_ == S::EShLangVertex && language_version_ < 150))) {
        set(B::EbtFloat, 1, fragment ? Q::EvqVaryingIn : Q::EvqVaryingOut, V::EbvClipDistance);
        set_array(3, 0);
        return;
    }
    if (legacy_desktop_ && name == "gl_TexCoord" && language_version_ < 150 &&
        (fragment || stage_ == S::EShLangVertex)) {
        set(B::EbtFloat, 4, fragment ? Q::EvqVaryingIn : Q::EvqVaryingOut, V::EbvTexCoord);
        set_array(4, 0);
        return;
    }
    if (legacy_desktop_ && name == "gl_ClipVertex" &&
        (stage_ == S::EShLangVertex || evaluation || geometry)) {
        set(B::EbtFloat, 4, Q::EvqClipVertex, V::EbvClipVertex);
        return;
    }

    if ((geometry && name == "gl_PrimitiveIDIn") ||
        ((geometry || control || evaluation || fragment) && name == "gl_PrimitiveID")) {
        const bool output = geometry && name == "gl_PrimitiveID";
        set(B::EbtInt, 1, output ? Q::EvqVaryingOut : Q::EvqVaryingIn, V::EbvPrimitiveId);
        // Geometry has separate input and output symbols with the same built-in semantic.
        if (output) {
            symbol.id_ = -8195;
        }
        type.qualifier_.precision_ = essl_ ? P::EpqHigh : P::EpqNone;
        type.qualifier_.flat_      = fragment;
        return;
    }

    if ((fragment || geometry || control || evaluation || stage_ == S::EShLangVertex) &&
        (name == "gl_Layer" || name == "gl_ViewportIndex")) {
        set(B::EbtInt,
            1,
            fragment ? Q::EvqVaryingIn : Q::EvqVaryingOut,
            name == "gl_Layer" ? V::EbvLayer : V::EbvViewportIndex);
        type.qualifier_.precision_ = essl_ ? P::EpqHigh : P::EpqNone;
        type.qualifier_.flat_      = fragment;
        return;
    }

    if (stage_ == S::EShLangCompute || stage_ == S::EShLangTask || stage_ == S::EShLangMesh) {
        if (name == "gl_GlobalInvocationID") {
            set(B::EbtUint, 3, Q::EvqVaryingIn, V::EbvGlobalInvocationId);
        } else if (name == "gl_LocalInvocationID") {
            set(B::EbtUint, 3, Q::EvqVaryingIn, V::EbvLocalInvocationId);
        } else if (name == "gl_LocalInvocationIndex") {
            set(B::EbtUint, 1, Q::EvqVaryingIn, V::EbvLocalInvocationIndex);
        } else if (name == "gl_NumWorkGroups") {
            set(B::EbtUint, 3, Q::EvqVaryingIn, V::EbvNumWorkGroups);
        } else if (name == "gl_WorkGroupID") {
            set(B::EbtUint, 3, Q::EvqVaryingIn, V::EbvWorkGroupId);
        } else if (name == "gl_WorkGroupSize") {
            set(B::EbtUint, 3, Q::EvqConst, V::EbvWorkGroupSize);
        }
        if (type.basic_type_ != B::EbtVoid) {
            type.qualifier_.precision_ = P::EpqHigh;
        }
        return;
    }

    if (fragment) {
        const bool legacyOutput =
            essl_ ? language_version_ == 100 : legacy_desktop_ || language_version_ < 420;
        if (legacyOutput && name == "gl_FragColor") {
            set(B::EbtFloat, 4, Q::EvqFragColor, V::EbvFragColor);
            type.qualifier_.precision_ = essl_ ? P::EpqMedium : P::EpqNone;
        } else if (legacyOutput && name == "gl_FragData") {
            set(B::EbtFloat, 4, Q::EvqFragColor, V::EbvFragData);
            type.qualifier_.precision_ = essl_ ? P::EpqMedium : P::EpqNone;
            set_array(0, static_cast<unsigned>(ResourceValue("gl_MaxDrawBuffers")));
        } else if (symbol.name_ == "gl_FragCoord") {
            set(B::EbtFloat, 4, Q::EvqFragCoord, V::EbvFragCoord);
            type.qualifier_.precision_ = !essl_                     ? P::EpqNone
                                         : language_version_ == 100 ? P::EpqMedium
                                                                    : P::EpqHigh;
        } else if (symbol.name_ == "gl_FragDepth" || symbol.name_ == "gl_FragDepthEXT") {
            set(B::EbtFloat, 1, Q::EvqFragDepth, V::EbvFragDepth);
            type.qualifier_.precision_ = essl_ ? P::EpqHigh : P::EpqNone;
        } else if (name == "gl_FragStencilRefARB" && !essl_ && language_version_ >= 140) {
            set(B::EbtInt, 1, Q::EvqFragStencil, V::EbvFragStencilRef);
        } else if (symbol.name_ == "gl_PointCoord") {
            set(B::EbtFloat, 2, Q::EvqPointCoord, V::EbvPointCoord);
            type.qualifier_.precision_ = essl_ ? P::EpqMedium : P::EpqNone;
        } else if (symbol.name_ == "gl_FrontFacing") {
            set(B::EbtBool, 1, Q::EvqFace, V::EbvFace);
        } else if (name == "gl_HelperInvocation") {
            set(B::EbtBool, 1, Q::EvqVaryingIn, V::EbvHelperInvocation);
        } else if (name == "gl_SampleID" || name == "gl_NumSamples") {
            const bool id = name == "gl_SampleID";
            set(B::EbtInt,
                1,
                id ? Q::EvqVaryingIn : Q::EvqUniform,
                id ? V::EbvSampleId : V::EbvSampleMask);
            type.qualifier_.precision_ = essl_ ? P::EpqLow : P::EpqNone;
            type.qualifier_.flat_      = id;
        } else if (name == "gl_SamplePosition") {
            set(B::EbtFloat, 2, Q::EvqVaryingIn, V::EbvSamplePosition);
            type.qualifier_.precision_ = essl_ ? P::EpqMedium : P::EpqNone;
        } else if (name == "gl_SampleMask" || name == "gl_SampleMaskIn") {
            const bool input = name == "gl_SampleMaskIn";
            set(B::EbtInt, 1, input ? Q::EvqVaryingIn : Q::EvqVaryingOut, V::EbvSampleMask);
            symbol.id_                 = input ? -8196 : -8197;
            type.qualifier_.precision_ = essl_ ? P::EpqHigh : P::EpqNone;
            type.qualifier_.flat_      = input;
            set_array(input ? 5 : 6, 0);
        } else if (legacy_desktop_ && name == "gl_FogFragCoord") {
            set(B::EbtFloat, 1, Q::EvqVaryingIn, V::EbvFogFragCoord);
        } else if (legacy_desktop_ && symbol.name_ == "gl_Color") {
            set(B::EbtFloat, 4, Q::EvqVaryingIn, V::EbvColor);
        } else if (legacy_desktop_ && symbol.name_ == "gl_SecondaryColor") {
            set(B::EbtFloat, 4, Q::EvqVaryingIn, V::EbvSecondaryColor);
        } else {
            ResolveExtendedFragmentInput(symbol);
        }
    } else if (
        stage_ == S::EShLangVertex || stage_ == S::EShLangGeometry ||
        stage_ == S::EShLangTessEvaluation) {
        if (symbol.name_ == "gl_Position") {
            set(B::EbtFloat, 4, Q::EvqPosition, V::EbvPosition);
            type.qualifier_.precision_ = essl_ ? P::EpqHigh : P::EpqNone;
        } else if (symbol.name_ == "gl_PointSize") {
            set(B::EbtFloat, 1, Q::EvqPointSize, V::EbvPointSize);
            type.qualifier_.precision_ = !essl_                     ? P::EpqNone
                                         : language_version_ == 100 ? P::EpqMedium
                                                                    : P::EpqHigh;
        } else if (
            stage_ == S::EShLangVertex && target_ >= GLSL_TARGET_VULKAN_1_0 &&
            (name == "gl_VertexIndex" || name == "gl_InstanceIndex")) {
            set(B::EbtInt,
                1,
                Q::EvqVaryingIn,
                name == "gl_VertexIndex" ? V::EbvVertexIndex : V::EbvInstanceIndex);
            type.qualifier_.precision_ = essl_ ? P::EpqHigh : P::EpqNone;
        } else if (
            stage_ == S::EShLangVertex && target_ < GLSL_TARGET_VULKAN_1_0 &&
            name == "gl_VertexID") {
            set(B::EbtInt, 1, Q::EvqVertexId, V::EbvVertexId);
            type.qualifier_.precision_ = essl_ ? P::EpqHigh : P::EpqNone;
        } else if (
            stage_ == S::EShLangVertex && target_ < GLSL_TARGET_VULKAN_1_0 &&
            name == "gl_InstanceID") {
            set(B::EbtInt, 1, Q::EvqInstanceId, V::EbvInstanceId);
            type.qualifier_.precision_ = essl_ ? P::EpqHigh : P::EpqNone;
        } else if (
            stage_ == S::EShLangVertex && (name == "gl_BaseVertex" || name == "gl_BaseVertexARB")) {
            set(B::EbtInt, 1, Q::EvqVaryingIn, V::EbvBaseVertex);
        } else if (
            stage_ == S::EShLangVertex &&
            (name == "gl_BaseInstance" || name == "gl_BaseInstanceARB")) {
            set(B::EbtInt, 1, Q::EvqVaryingIn, V::EbvBaseInstance);
        } else if (stage_ == S::EShLangVertex && (name == "gl_DrawID" || name == "gl_DrawIDARB")) {
            set(B::EbtInt, 1, Q::EvqVaryingIn, V::EbvDrawId);
        } else if (stage_ == S::EShLangVertex && legacy_desktop_) {
            if (symbol.name_ == "gl_Vertex") {
                set(B::EbtFloat, 4, Q::EvqVaryingIn, V::EbvVertex);
            } else if (symbol.name_ == "gl_Normal") {
                set(B::EbtFloat, 3, Q::EvqVaryingIn, V::EbvNormal);
            } else if (symbol.name_ == "gl_Color") {
                set(B::EbtFloat, 4, Q::EvqVaryingIn, V::EbvColor);
            } else if (symbol.name_ == "gl_SecondaryColor") {
                set(B::EbtFloat, 4, Q::EvqVaryingIn, V::EbvSecondaryColor);
            } else if (symbol.name_ == "gl_FogCoord") {
                set(B::EbtFloat, 1, Q::EvqVaryingIn, V::EbvFogFragCoord);
            } else if (name == "gl_FogFragCoord") {
                set(B::EbtFloat, 1, Q::EvqVaryingOut, V::EbvFogFragCoord);
            } else if (symbol.name_ == "gl_FrontColor") {
                set(B::EbtFloat, 4, Q::EvqVaryingOut, V::EbvFrontColor);
            } else if (symbol.name_ == "gl_BackColor") {
                set(B::EbtFloat, 4, Q::EvqVaryingOut, V::EbvBackColor);
            } else if (symbol.name_ == "gl_FrontSecondaryColor") {
                set(B::EbtFloat, 4, Q::EvqVaryingOut, V::EbvFrontSecondaryColor);
            } else if (symbol.name_ == "gl_BackSecondaryColor") {
                set(B::EbtFloat, 4, Q::EvqVaryingOut, V::EbvBackSecondaryColor);
            } else if (
                symbol.name_.size() == 17 && symbol.name_.compare(0, 16, "gl_MultiTexCoord") == 0 &&
                symbol.name_.back() >= '0' && symbol.name_.back() <= '7') {
                const auto slot = symbol.name_.back() - '0';
                set(B::EbtFloat,
                    4,
                    Q::EvqVaryingIn,
                    static_cast<V>(static_cast<int>(V::EbvMultiTexCoord0) + slot));
            }
        }
    }
}

}
