/**
 * @file sp-resource-limit.cc
 * @brief Resolves implementation-dependent scalar GLSL and ESSL constants.
 */

#include "sp-state.h"
#include <algorithm>
#include <iterator>

namespace GLSL {

namespace {

/**
 * @brief Names a scalar resource and the first language version providing it.
 */
struct ResourceLimit {
    /**
     * @brief Exact source spelling.
     */
    std::string_view name_;

    /**
     * @brief Value in the default reference resource configuration.
     */
    int value_;

    /**
     * @brief Earliest desktop version, or zero for an ESSL-only constant.
     */
    int desktop_;

    /**
     * @brief Earliest ESSL version, or zero for a desktop-only constant.
     */
    int essl_;
};

/**
 * @brief Scalar limits ordered by source spelling for allocation-free lookup.
 *
 * Defaults match the resource configuration of the pinned glslang 16.0.0 reference.
 */
// clang-format off
constexpr ResourceLimit kResourceLimits[] = {
    {"gl_MaxAtomicCounterBindings"                 ,     1, 420, 310},
    {"gl_MaxAtomicCounterBufferSize"               , 16384, 420, 310},
    {"gl_MaxClipDistances"                         ,     8, 130,   0},
    {"gl_MaxClipPlanes"                            ,     6, 110,   0},
    {"gl_MaxCombinedAtomicCounterBuffers"          ,     1, 420, 310},
    {"gl_MaxCombinedAtomicCounters"                ,     8, 420, 310},
    {"gl_MaxCombinedClipAndCullDistances"          ,     8, 450,   0},
    {"gl_MaxCombinedImageUniforms"                 ,     8, 130, 310},
    {"gl_MaxCombinedImageUnitsAndFragmentOutputs"  ,     8, 130,   0},
    {"gl_MaxCombinedShaderOutputResources"         ,     8, 130, 310},
    {"gl_MaxCombinedTextureImageUnits"             ,    80, 110, 100},
    {"gl_MaxComputeAtomicCounterBuffers"           ,     1, 420, 310},
    {"gl_MaxComputeAtomicCounters"                 ,     8, 420, 310},
    {"gl_MaxComputeImageUniforms"                  ,     8, 420, 310},
    {"gl_MaxComputeTextureImageUnits"              ,    16, 420, 310},
    {"gl_MaxComputeUniformComponents"              ,  1024, 420, 310},
    {"gl_MaxComputeWorkGroupCountX"                 , 65535,   0,   0},
    {"gl_MaxComputeWorkGroupCountY"                 , 65535,   0,   0},
    {"gl_MaxComputeWorkGroupCountZ"                 , 65535,   0,   0},
    {"gl_MaxComputeWorkGroupSizeX"                  ,  1024,   0,   0},
    {"gl_MaxComputeWorkGroupSizeY"                  ,  1024,   0,   0},
    {"gl_MaxComputeWorkGroupSizeZ"                  ,    64,   0,   0},
    {"gl_MaxCullDistances"                         ,     8, 450,   0},
    {"gl_MaxDrawBuffers"                           ,    32, 110, 100},
    {"gl_MaxDualSourceDrawBuffersEXT"              ,     1,   0, 100},
    {"gl_MaxFragmentAtomicCounterBuffers"          ,     1, 420, 310},
    {"gl_MaxFragmentAtomicCounters"                ,     8, 420, 310},
    {"gl_MaxFragmentImageUniforms"                 ,     8, 130, 310},
    {"gl_MaxFragmentInputComponents"               ,   128, 150,   0},
    {"gl_MaxFragmentInputVectors"                  ,    15,   0, 300},
    {"gl_MaxFragmentUniformComponents"             ,  4096, 110,   0},
    {"gl_MaxFragmentUniformVectors"                ,    16, 410, 100},
    {"gl_MaxGeometryAtomicCounterBuffers"          ,     0, 420, 310},
    {"gl_MaxGeometryAtomicCounters"                ,     0, 420, 310},
    {"gl_MaxGeometryImageUniforms"                 ,     0, 130, 310},
    {"gl_MaxGeometryInputComponents"               ,    64, 150, 310},
    {"gl_MaxGeometryOutputComponents"              ,   128, 150, 310},
    {"gl_MaxGeometryOutputVertices"                ,   256, 150, 310},
    {"gl_MaxGeometryTextureImageUnits"             ,    16, 150, 310},
    {"gl_MaxGeometryTotalOutputComponents"         ,  1024, 150, 310},
    {"gl_MaxGeometryUniformComponents"             ,  1024, 150, 310},
    {"gl_MaxGeometryVaryingComponents"             ,    64, 150,   0},
    {"gl_MaxImageSamples"                          ,     0, 130,   0},
    {"gl_MaxImageUnits"                            ,     8, 130, 310},
    {"gl_MaxLights"                                ,    32, 110,   0},
    {"gl_MaxMeshViewCountNV"                       ,     4, 450, 320},
    {"gl_MaxPatchVertices"                         ,    32, 150, 310},
    {"gl_MaxProgramTexelOffset"                    ,     7, 130, 300},
    {"gl_MaxSamples"                               ,     4, 450, 310},
    {"gl_MaxTessControlAtomicCounterBuffers"       ,     0, 420, 320},
    {"gl_MaxTessControlAtomicCounters"             ,     0, 420, 320},
    {"gl_MaxTessControlImageUniforms"              ,     0, 130, 320},
    {"gl_MaxTessControlInputComponents"            ,   128, 150, 310},
    {"gl_MaxTessControlOutputComponents"           ,   128, 150, 310},
    {"gl_MaxTessControlTextureImageUnits"          ,    16, 150, 310},
    {"gl_MaxTessControlTotalOutputComponents"      ,  4096, 150, 310},
    {"gl_MaxTessControlUniformComponents"          ,  1024, 150, 310},
    {"gl_MaxTessEvaluationAtomicCounterBuffers"    ,     0, 420, 320},
    {"gl_MaxTessEvaluationAtomicCounters"          ,     0, 420, 320},
    {"gl_MaxTessEvaluationImageUniforms"           ,     0, 130, 320},
    {"gl_MaxTessEvaluationInputComponents"         ,   128, 150, 310},
    {"gl_MaxTessEvaluationOutputComponents"        ,   128, 150, 310},
    {"gl_MaxTessEvaluationTextureImageUnits"       ,    16, 150, 310},
    {"gl_MaxTessEvaluationUniformComponents"       ,  1024, 150, 310},
    {"gl_MaxTessGenLevel"                          ,    64, 150, 310},
    {"gl_MaxTessPatchComponents"                   ,   120, 150, 310},
    {"gl_MaxTextureCoords"                         ,    32, 110,   0},
    {"gl_MaxTextureImageUnits"                     ,    32, 110, 100},
    {"gl_MaxTextureUnits"                          ,    32, 110,   0},
    {"gl_MaxTransformFeedbackBuffers"              ,     4, 430,   0},
    {"gl_MaxTransformFeedbackInterleavedComponents",   64, 430,   0},
    {"gl_MaxVaryingComponents"                     ,    60, 130,   0},
    {"gl_MaxVaryingFloats"                         ,    64, 110,   0},
    {"gl_MaxVaryingVectors"                        ,     8, 410, 100},
    {"gl_MaxVertexAtomicCounterBuffers"            ,     0, 420, 310},
    {"gl_MaxVertexAtomicCounters"                  ,     0, 420, 310},
    {"gl_MaxVertexAttribs"                         ,    64, 110, 100},
    {"gl_MaxVertexImageUniforms"                   ,     0, 130, 310},
    {"gl_MaxVertexOutputComponents"                ,    64, 150,   0},
    {"gl_MaxVertexOutputVectors"                   ,    16,   0, 300},
    {"gl_MaxVertexTextureImageUnits"               ,    32, 110, 100},
    {"gl_MaxVertexUniformComponents"               ,  4096, 110,   0},
    {"gl_MaxVertexUniformVectors"                  ,   128, 410, 100},
    {"gl_MaxViewports"                             ,    16, 150,   0},
    {"gl_MinProgramTexelOffset"                    ,    -8, 130, 300},
};
// clang-format on

/**
 * @brief Searches the small immutable resource table by exact GLSL spelling.
 * @param name Name of an implementation-dependent scalar constant.
 * @return Pointer to the resource, or null for an unknown name.
 */
const ResourceLimit* FindResource(std::string_view name) noexcept {
    const auto* found = std::lower_bound(
        std::begin(kResourceLimits),
        std::end(kResourceLimits),
        name,
        [](const ResourceLimit& entry, std::string_view spelling) {
            return entry.name_ < spelling;
        });
    return found != std::end(kResourceLimits) && found->name_ == name ? found : nullptr;
}

}

/**
 * @brief Persists a device limit without allocating storage for the name.
 * @param name Exact GLSL spelling.
 * @param value Replacement value.
 * @return Whether the resource and value are supported.
 */
bool ParserState::SetResourceLimit(std::string_view name, int value) noexcept {
    static_assert(std::size(kResourceLimits) == kResourceLimitCount);
    const auto* limit = FindResource(name);
    if (limit == nullptr || (value < 0 && name != "gl_MinProgramTexelOffset")) {
        return false;
    }

    const auto index           = limit - kResourceLimits;
    resource_overrides_[index] = value;
    resource_overridden_.set(index);
    return true;
}

/**
 * @brief Reads an effective scalar limit for a built-in type or expression.
 * @param name Exact spelling of the resource.
 * @return Configured value, or zero for a name absent from the table.
 */
int ParserState::ResourceValue(std::string_view name) const noexcept {
    const auto* limit = FindResource(name);
    if (limit == nullptr) {
        return 0;
    }

    const auto index = limit - kResourceLimits;
    return resource_overridden_[index] ? resource_overrides_[index] : limit->value_;
}

/**
 * @brief Lowers scalar limits and three-component compute limits to typed constants.
 * @param name Source identifier.
 * @param spelling Identifier spelling without allocating.
 * @return Arena-owned constant, or null when the active language has no such limit.
 */
IrConstantUnion* ParserState::ResolveResourceConstant(
    const ParserToken& name,
    std::string_view   spelling) {
    const bool count = spelling == "gl_MaxComputeWorkGroupCount";
    if (count || spelling == "gl_MaxComputeWorkGroupSize") {
        if (language_version_ < (essl_ ? 310 : 420)) {
            return nullptr;
        }
        const IrConstant values[] = {
            IrConstant(ResourceValue(
                count ? "gl_MaxComputeWorkGroupCountX" : "gl_MaxComputeWorkGroupSizeX")),
            IrConstant(ResourceValue(
                count ? "gl_MaxComputeWorkGroupCountY" : "gl_MaxComputeWorkGroupSizeY")),
            IrConstant(ResourceValue(
                count ? "gl_MaxComputeWorkGroupCountZ" : "gl_MaxComputeWorkGroupSizeZ")),
        };
        IrType type;
        type.basic_type_         = IrBasicType::EbtInt;
        type.vector_size_        = 3;
        type.qualifier_.storage_ = IrStorageQualifier::EvqConst;
        auto* constant           = arena_.MakeConstant(type, values, std::size(values));
        Locate(*constant, name);
        return constant;
    }
    const auto* limit = FindResource(spelling);
    if (limit == nullptr) {
        return nullptr;
    }

    const int version = essl_ ? limit->essl_ : limit->desktop_;
    if (version == 0 || language_version_ < version ||
        (essl_ && spelling == "gl_MaxVaryingVectors" && language_version_ != 100) ||
        (!essl_ && spelling == "gl_MaxVaryingFloats" && language_version_ >= 420 &&
         !legacy_desktop_)) {
        return nullptr;
    }

    const auto index = limit - kResourceLimits;
    const int  value = resource_overridden_[index] ? resource_overrides_[index] : limit->value_;
    IrType     type;
    type.basic_type_         = IrBasicType::EbtInt;
    type.qualifier_.storage_ = IrStorageQualifier::EvqConst;
    if ((essl_ && version <= 300) || spelling == "gl_MinProgramTexelOffset" ||
        spelling == "gl_MaxProgramTexelOffset") {
        type.qualifier_.precision_ = IrPrecisionQualifier::EpqMedium;
    }
    auto* constant = arena_.MakeConstant(type, IrConstant(value));
    Locate(*constant, name);
    return constant;
}

}
