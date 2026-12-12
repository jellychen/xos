/**
 * @file sp-ray-builtins.cc
 * @brief Binds ray tracing stage inputs and lowers the extension's named constants.
 */

#include "sp-state.h"
#include <algorithm>
#include <iterator>

namespace GLSL {

namespace {

using B = IrBasicType;
using V = IrBuiltInVariable;
using S = IrShaderStage;

constexpr unsigned RAYGEN    = 1u << static_cast<unsigned>(S::EShLangRayGen);
constexpr unsigned INTERSECT = 1u << static_cast<unsigned>(S::EShLangIntersect);
constexpr unsigned HIT       = (1u << static_cast<unsigned>(S::EShLangAnyHit)) |
                         (1u << static_cast<unsigned>(S::EShLangClosestHit));
constexpr unsigned MISS     = 1u << static_cast<unsigned>(S::EShLangMiss);
constexpr unsigned CALLABLE = 1u << static_cast<unsigned>(S::EShLangCallable);
constexpr unsigned ALL_RAY  = RAYGEN | INTERSECT | HIT | MISS | CALLABLE;

/**
 * @brief Describes an input supplied by a ray tracing shader stage.
 */
struct RayInput {
    /**
     * @brief Exact source identifier.
     */
    std::string_view name_;

    /**
     * @brief Built-in semantic identity shared by the EXT and NV spellings.
     */
    V semantic_;

    /**
     * @brief Scalar component type.
     */
    B component_;

    /**
     * @brief Vector width or matrix column count.
     */
    unsigned width_;

    /**
     * @brief Matrix row count, or zero for a vector or scalar.
     */
    unsigned rows_;

    /**
     * @brief Fixed outer array extent, or zero for a non-array value.
     */
    unsigned extent_;

    /**
     * @brief Shader stages exposing the input, or zero for a common declaration.
     */
    unsigned stages_;
};

/**
 * @brief Ordered by spelling for allocation-free lookup of stage inputs.
 */
constexpr RayInput kRayInputs[] = {
    {                         "gl_ClusterIDNV",                       V::EbvClusterIDNV,   B::EbtInt, 1, 0, 0, HIT},
    {                         "gl_CullMaskEXT",                          V::EbvCullMask,  B::EbtUint, 1, 0, 0, INTERSECT | HIT | MISS},
    {                    "gl_CurrentRayTimeNV",                  V::EbvCurrentRayTimeNV, B::EbtFloat, 1, 0, 0, INTERSECT | HIT | MISS},
    {                         "gl_DeviceIndex",                       V::EbvDeviceIndex,   B::EbtInt, 1, 0, 0, RAYGEN | INTERSECT | HIT | MISS},
    {                    "gl_GeometryIndexEXT",                     V::EbvGeometryIndex,   B::EbtInt, 1, 0, 0, INTERSECT | HIT},
    {                          "gl_HitIsLSSNV",                        V::EbvHitIsLSSNV,  B::EbtBool, 1, 0, 0, HIT},
    {                       "gl_HitIsSphereNV",                     V::EbvHitIsSphereNV,  B::EbtBool, 1, 0, 0, HIT},
    {    "gl_HitKindBackFacingMicroTriangleNV",  V::EbvHitKindBackFacingMicroTriangleNV,  B::EbtUint, 1, 0, 0, 0},
    {                          "gl_HitKindEXT",                           V::EbvHitKind,  B::EbtUint, 1, 0, 0, HIT},
    {   "gl_HitKindFrontFacingMicroTriangleNV", V::EbvHitKindFrontFacingMicroTriangleNV,  B::EbtUint, 1, 0, 0, 0},
    {                           "gl_HitKindNV",                           V::EbvHitKind,  B::EbtUint, 1, 0, 0, HIT},
    {                   "gl_HitLSSPositionsNV",                 V::EbvHitLSSPositionsNV, B::EbtFloat, 3, 0, 2, HIT},
    {                       "gl_HitLSSRadiiNV",                     V::EbvHitLSSRadiiNV, B::EbtFloat, 1, 0, 2, HIT},
    {"gl_HitMicroTriangleVertexBarycentricsNV",               V::EbvMicroTriangleBaryNV, B::EbtFloat, 2, 0, 3, HIT},
    {   "gl_HitMicroTriangleVertexPositionsNV",           V::EbvMicroTrianglePositionNV, B::EbtFloat, 3, 0, 3, HIT},
    {                 "gl_HitSpherePositionNV",               V::EbvHitSpherePositionNV, B::EbtFloat, 3, 0, 0, HIT},
    {                   "gl_HitSphereRadiusNV",                 V::EbvHitSphereRadiusNV, B::EbtFloat, 1, 0, 0, HIT},
    {       "gl_HitTriangleVertexPositionsEXT",                     V::EbvPositionFetch, B::EbtFloat, 3, 0, 3, HIT},
    {                 "gl_IncomingRayFlagsEXT",                  V::EbvIncomingRayFlags,  B::EbtUint, 1, 0, 0, INTERSECT | HIT | MISS},
    {                  "gl_IncomingRayFlagsNV",                  V::EbvIncomingRayFlags,  B::EbtUint, 1, 0, 0, INTERSECT | HIT | MISS},
    {              "gl_InstanceCustomIndexEXT",               V::EbvInstanceCustomIndex,   B::EbtInt, 1, 0, 0, INTERSECT | HIT},
    {               "gl_InstanceCustomIndexNV",               V::EbvInstanceCustomIndex,   B::EbtInt, 1, 0, 0, INTERSECT | HIT},
    {                          "gl_InstanceID",                        V::EbvInstanceId,   B::EbtInt, 1, 0, 0, INTERSECT | HIT},
    {                         "gl_LaunchIDEXT",                          V::EbvLaunchId,  B::EbtUint, 3, 0, 0, ALL_RAY},
    {                          "gl_LaunchIDNV",                          V::EbvLaunchId,  B::EbtUint, 3, 0, 0, ALL_RAY},
    {                       "gl_LaunchSizeEXT",                        V::EbvLaunchSize,  B::EbtUint, 3, 0, 0, ALL_RAY},
    {                        "gl_LaunchSizeNV",                        V::EbvLaunchSize,  B::EbtUint, 3, 0, 0, ALL_RAY},
    {               "gl_ObjectRayDirectionEXT",                V::EbvObjectRayDirection, B::EbtFloat, 3, 0, 0, INTERSECT | HIT},
    {                "gl_ObjectRayDirectionNV",                V::EbvObjectRayDirection, B::EbtFloat, 3, 0, 0, INTERSECT | HIT | MISS},
    {                  "gl_ObjectRayOriginEXT",                   V::EbvObjectRayOrigin, B::EbtFloat, 3, 0, 0, INTERSECT | HIT},
    {                   "gl_ObjectRayOriginNV",                   V::EbvObjectRayOrigin, B::EbtFloat, 3, 0, 0, INTERSECT | HIT | MISS},
    {                 "gl_ObjectToWorld3x4EXT",                  V::EbvObjectToWorld3x4, B::EbtFloat, 3, 4, 0, INTERSECT | HIT},
    {                    "gl_ObjectToWorldEXT",                     V::EbvObjectToWorld, B::EbtFloat, 4, 3, 0, INTERSECT | HIT},
    {                     "gl_ObjectToWorldNV",                     V::EbvObjectToWorld, B::EbtFloat, 4, 3, 0, INTERSECT | HIT},
    {                         "gl_PrimitiveID",                       V::EbvPrimitiveId,   B::EbtInt, 1, 0, 0, INTERSECT | HIT},
    {                          "gl_RayTmaxEXT",                           V::EbvRayTmax, B::EbtFloat, 1, 0, 0, INTERSECT | HIT | MISS},
    {                           "gl_RayTmaxNV",                           V::EbvRayTmax, B::EbtFloat, 1, 0, 0, INTERSECT | HIT | MISS},
    {                          "gl_RayTminEXT",                           V::EbvRayTmin, B::EbtFloat, 1, 0, 0, INTERSECT | HIT | MISS},
    {                           "gl_RayTminNV",                           V::EbvRayTmin, B::EbtFloat, 1, 0, 0, INTERSECT | HIT | MISS},
    {                "gl_WorldRayDirectionEXT",                 V::EbvWorldRayDirection, B::EbtFloat, 3, 0, 0, INTERSECT | HIT | MISS},
    {                 "gl_WorldRayDirectionNV",                 V::EbvWorldRayDirection, B::EbtFloat, 3, 0, 0, INTERSECT | HIT | MISS},
    {                   "gl_WorldRayOriginEXT",                    V::EbvWorldRayOrigin, B::EbtFloat, 3, 0, 0, INTERSECT | HIT | MISS},
    {                    "gl_WorldRayOriginNV",                    V::EbvWorldRayOrigin, B::EbtFloat, 3, 0, 0, INTERSECT | HIT | MISS},
    {                 "gl_WorldToObject3x4EXT",                  V::EbvWorldToObject3x4, B::EbtFloat, 3, 4, 0, INTERSECT | HIT},
    {                    "gl_WorldToObjectEXT",                     V::EbvWorldToObject, B::EbtFloat, 4, 3, 0, INTERSECT | HIT},
    {                     "gl_WorldToObjectNV",                     V::EbvWorldToObject, B::EbtFloat, 4, 3, 0, INTERSECT | HIT},
};

static_assert([] {
    for (std::size_t i = 1; i < std::size(kRayInputs); ++i) {
        if (kRayInputs[i - 1].name_ >= kRayInputs[i].name_) {
            return false;
        }
    }
    return true;
}());

}

/**
 * @brief Assigns the semantic identity and type of a ray tracing stage input.
 * @param symbol Unbound source reference.
 * @return Whether this stage declares the input.
 */
bool ParserState::ResolveRayVariable(IrSymbol& symbol) {
    if (essl_ || language_version_ < 460) {
        return false;
    }
    auto       name  = std::string_view(symbol.name_);
    const bool hit_t = name == "gl_HitTEXT" || name == "gl_HitTNV";
    if (hit_t) {
        name = name == "gl_HitTEXT" ? "gl_RayTmaxEXT" : "gl_RayTmaxNV";
    }

    const auto* entry = std::lower_bound(
        std::begin(kRayInputs),
        std::end(kRayInputs),
        name,
        [](const RayInput& input, std::string_view spelling) { return input.name_ < spelling; });
    const auto stage_bit = 1u << static_cast<unsigned>(stage_);
    if (entry == std::end(kRayInputs) || entry->name_ != name ||
        (entry->stages_ != 0 && (entry->stages_ & stage_bit) == 0) ||
        (hit_t && (HIT & stage_bit) == 0)) {
        return false;
    }

    // The common micro-triangle inputs have a dedicated built-in semantic in ray stages.
    const bool ray_stage = (stage_bit & ALL_RAY) != 0;
    const auto semantic  = ray_stage ? entry->semantic_ : V::EbvNone;
    auto& type                = symbol.type_;
    type.basic_type_          = entry->component_;
    type.vector_size_         = entry->rows_ == 0 ? entry->width_ : 0;
    type.matrix_cols_         = entry->rows_ == 0 ? 0 : entry->width_;
    type.matrix_rows_         = entry->rows_;
    type.qualifier_.built_in_ = semantic;
    type.qualifier_.storage_  = IrStorageQualifier::EvqVaryingIn;
    type.qualifier_.volatil_  = name == "gl_RayTmaxEXT" && stage_ == S::EShLangIntersect;
    type.qualifier_.precision_ = name == "gl_DeviceIndex" || entry->stages_ == 0
                                     ? IrPrecisionQualifier::EpqHigh
                                     : IrPrecisionQualifier::EpqNone;
    if (entry->extent_ != 0) {
        auto*& array = ray_input_arrays_[entry->extent_ - 2];
        if (array == nullptr) {
            array = MakeBuiltinArray(entry->extent_);
        }
        type.array_sizes_ = array;
    }
    if (hit_t) {
        symbol.name_ = name;
    }
    // Use the semantic identity for stable binding even on the common declarations.
    symbol.id_ = -1 - static_cast<long long>(entry->semantic_);
    return true;
}

/**
 * @brief Lowers a named ray constant to its correctly signed integer value.
 * @param token Original identifier token.
 * @param name Exact source spelling.
 * @return Arena-owned constant or null for another identifier.
 */
IrConstantUnion* ParserState::ResolveRayConstant(const ParserToken& token, std::string_view name) {
    if (essl_ || language_version_ < 460) {
        return nullptr;
    }
    constexpr std::pair<std::string_view, int> constants[] = {
        {                          "gl_ClusterIDNoneNV",   -1},
        {             "gl_HitKindBackFacingTriangleEXT",  255},
        {            "gl_HitKindFrontFacingTriangleEXT",  254},
        {       "gl_RayFlagsCullBackFacingTrianglesEXT",   16},
        {        "gl_RayFlagsCullBackFacingTrianglesNV",   16},
        {      "gl_RayFlagsCullFrontFacingTrianglesEXT",   32},
        {       "gl_RayFlagsCullFrontFacingTrianglesNV",   32},
        {                  "gl_RayFlagsCullNoOpaqueEXT",  128},
        {                   "gl_RayFlagsCullNoOpaqueNV",  128},
        {                    "gl_RayFlagsCullOpaqueEXT",   64},
        {                     "gl_RayFlagsCullOpaqueNV",   64},
        {    "gl_RayFlagsForceOpacityMicromap2StateEXT", 1024},
        {                      "gl_RayFlagsNoOpaqueEXT",    2},
        {                       "gl_RayFlagsNoOpaqueNV",    2},
        {                          "gl_RayFlagsNoneEXT",    0},
        {                           "gl_RayFlagsNoneNV",    0},
        {                        "gl_RayFlagsOpaqueEXT",    1},
        {                         "gl_RayFlagsOpaqueNV",    1},
        {                      "gl_RayFlagsSkipAABBEXT",  512},
        {          "gl_RayFlagsSkipBuiltinPrimitivesNV",  256},
        {          "gl_RayFlagsSkipClosestHitShaderEXT",    8},
        {           "gl_RayFlagsSkipClosestHitShaderNV",    8},
        {                 "gl_RayFlagsSkipTrianglesEXT",  256},
        {           "gl_RayFlagsTerminateOnFirstHitEXT",    4},
        {            "gl_RayFlagsTerminateOnFirstHitNV",    4},
        {     "gl_RayQueryCandidateIntersectionAABBEXT",    1},
        {         "gl_RayQueryCandidateIntersectionEXT",    0},
        { "gl_RayQueryCandidateIntersectionTriangleEXT",    0},
        {         "gl_RayQueryCommittedIntersectionEXT",    1},
        {"gl_RayQueryCommittedIntersectionGeneratedEXT",    2},
        {     "gl_RayQueryCommittedIntersectionNoneEXT",    0},
        { "gl_RayQueryCommittedIntersectionTriangleEXT",    1},
    };
    const auto* entry = std::lower_bound(
        std::begin(constants),
        std::end(constants),
        name,
        [](const auto& constant, std::string_view spelling) { return constant.first < spelling; });
    if (entry == std::end(constants) || entry->first != name) {
        return nullptr;
    }

    const int value = entry->second;
    IrType    type;
    type.basic_type_         = value < 0 ? B::EbtInt : B::EbtUint;
    type.qualifier_.storage_ = IrStorageQualifier::EvqConst;
    const auto payload = value < 0 ? IrConstant(value) : IrConstant(static_cast<unsigned>(value));
    auto*      result  = arena_.MakeConstant(type, payload);
    Locate(*result, token);
    return result;
}

}
