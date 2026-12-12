/**
 * @file sp-subgroup-variable.cc
 * @brief Resolves the standard subgroup stage inputs.
 */

#include "sp-state.h"

namespace GLSL {

/**
 * @brief Assigns the input shape and stage qualifiers for standard subgroup variables.
 * @param symbol Unbound source reference.
 * @return Whether the source names an available subgroup variable.
 */
bool ParserState::ResolveSubgroupVariable(IrSymbol& symbol) const noexcept {
    using S = IrShaderStage;
    using V = IrBuiltInVariable;
    using P = IrPrecisionQualifier;
    if (language_version_ < (essl_ ? 310 : 140)) {
        return false;
    }

    const auto name     = std::string_view(symbol.name_);
    const bool subgroup = name.substr(0, 11) == "gl_Subgroup";
    const bool workgroup =
        stage_ == S::EShLangCompute || stage_ == S::EShLangTask || stage_ == S::EShLangMesh;
    auto       builtin     = V::EbvNone;
    unsigned   width       = 1;
    auto       basic       = IrBasicType::EbtUint;
    auto       precision   = P::EpqHigh;
    const bool fragment    = stage_ == S::EShLangFragment;
    const bool ray_dynamic = stage_ == S::EShLangRayGen || stage_ == S::EShLangIntersect ||
                             stage_ == S::EShLangClosestHit || stage_ == S::EShLangMiss ||
                             stage_ == S::EShLangCallable;
    auto storage = IrStorageQualifier::EvqVaryingIn;
    bool flat    = fragment;
    bool varying = subgroup;
    if (name == "gl_SubgroupSize" || name == "gl_SubgroupInvocationID") {
        builtin   = name == "gl_SubgroupSize" ? V::EbvSubgroupSize2 : V::EbvSubgroupInvocation2;
        precision = P::EpqMedium;
    } else if (workgroup && (name == "gl_NumSubgroups" || name == "gl_SubgroupID")) {
        builtin = name == "gl_NumSubgroups" ? V::EbvNumSubgroups : V::EbvSubgroupID;
    } else if (!essl_ && language_version_ >= 450 && name.substr(0, 11) == "gl_SubGroup") {
        constexpr std::pair<std::string_view, V> variables[] = {
            {      "gl_SubGroupSizeARB",       V::EbvSubGroupSize},
            {"gl_SubGroupInvocationARB", V::EbvSubGroupInvocation},
            {    "gl_SubGroupEqMaskARB",     V::EbvSubGroupEqMask},
            {    "gl_SubGroupGeMaskARB",     V::EbvSubGroupGeMask},
            {    "gl_SubGroupGtMaskARB",     V::EbvSubGroupGtMask},
            {    "gl_SubGroupLeMaskARB",     V::EbvSubGroupLeMask},
            {    "gl_SubGroupLtMaskARB",     V::EbvSubGroupLtMask},
        };
        for (const auto& [spelling, kind] : variables) {
            if (name == spelling) {
                builtin = kind;
                break;
            }
        }
        precision = P::EpqNone;
        varying   = true;
        if (builtin == V::EbvSubGroupSize && target_ < GLSL_TARGET_VULKAN_1_0) {
            storage = IrStorageQualifier::EvqUniform;
            flat    = false;
        } else if (builtin >= V::EbvSubGroupEqMask && builtin <= V::EbvSubGroupLtMask) {
            basic = IrBasicType::EbtUint64;
        }
    } else {
        constexpr std::pair<std::string_view, V> variables[] = {
            {"gl_SubgroupEqMask", V::EbvSubgroupEqMask2},
            {"gl_SubgroupGeMask", V::EbvSubgroupGeMask2},
            {"gl_SubgroupGtMask", V::EbvSubgroupGtMask2},
            {"gl_SubgroupLeMask", V::EbvSubgroupLeMask2},
            {"gl_SubgroupLtMask", V::EbvSubgroupLtMask2},
            {  "gl_CoreCountARM",    V::EbvCoreCountARM},
            {     "gl_CoreIDARM",       V::EbvCoreIDARM},
            {  "gl_CoreMaxIDARM",    V::EbvCoreMaxIDARM},
            {     "gl_WarpIDARM",       V::EbvWarpIDARM},
            {  "gl_WarpMaxIDARM",    V::EbvWarpMaxIDARM},
            {  "gl_WarpsPerSMNV",      V::EbvWarpsPerSM},
            {     "gl_SMCountNV",         V::EbvSMCount},
            {      "gl_WarpIDNV",          V::EbvWarpID},
            {        "gl_SMIDNV",            V::EbvSMID},
        };
        for (const auto& [spelling, kind] : variables) {
            if (name == spelling) {
                builtin = kind;
                width   = subgroup ? 4 : 1;
                varying |= kind == V::EbvWarpID || kind == V::EbvSMID;
                break;
            }
        }
    }
    if (builtin == V::EbvNone) {
        return false;
    }

    auto& type                 = symbol.type_;
    type.basic_type_           = basic;
    type.vector_size_          = width;
    type.qualifier_.storage_   = storage;
    type.qualifier_.precision_ = precision;
    type.qualifier_.built_in_  = builtin;
    type.qualifier_.flat_      = flat;
    type.qualifier_.volatil_   = varying && ray_dynamic;
    symbol.id_                 = -1 - static_cast<long long>(builtin);
    return true;
}

}
