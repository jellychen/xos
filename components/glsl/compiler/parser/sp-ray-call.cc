/**
 * @file sp-ray-call.cc
 * @brief Types the ray query and ray tracing intrinsics supplied by GLSL extensions.
 */

#include "sp-state.h"
#include <algorithm>
#include <initializer_list>
#include <iterator>
#include <limits>
#include <tuple>

namespace GLSL {

namespace {

using B = IrBasicType;
using O = IrOperatorKind;
using S = IrShaderStage;

/**
 * @brief Scalar, vector, matrix, opaque and fixed array types used in ray signatures.
 */
enum class RayType {
    VOID,
    BOOL,
    UINT,
    INT,
    FLOAT,
    FLOAT2,
    FLOAT3,
    FLOAT4_BY_3,
    QUERY,
    ACCELERATION,
    FLOAT3_ARRAY3,
    FLOAT3_ARRAY2,
    FLOAT_ARRAY2,
    INT2,
    UINT2,
    HIT_OBJECT,
};

using T = RayType;

/**
 * @brief Describes the component type, width, matrix rows and outer array extent.
 */
constexpr std::tuple<B, unsigned, unsigned, unsigned> kShapes[] = {
    {B::EbtVoid, 1, 0, 0},
    {B::EbtBool, 1, 0, 0},
    {B::EbtUint, 1, 0, 0},
    {B::EbtInt, 1, 0, 0},
    {B::EbtFloat, 1, 0, 0},
    {B::EbtFloat, 2, 0, 0},
    {B::EbtFloat, 3, 0, 0},
    {B::EbtFloat, 4, 3, 0},
    {B::EbtRayQuery, 1, 0, 0},
    {B::EbtAccStruct, 1, 0, 0},
    {B::EbtFloat, 3, 0, 3},
    {B::EbtFloat, 3, 0, 2},
    {B::EbtFloat, 1, 0, 2},
    {B::EbtInt, 2, 0, 0},
    {B::EbtUint, 2, 0, 0},
    {B::EbtHitObjectNV, 1, 0, 0},
};

/**
 * @brief Gives a shader stage its bit in a signature's availability mask.
 * @param stage Shader stage.
 * @return Single stage bit.
 */
constexpr unsigned Stage(S stage) noexcept {
    const auto slot = static_cast<unsigned>(stage);
    return slot < std::numeric_limits<unsigned>::digits ? 1u << slot : 0;
}

constexpr auto kTraceStages =
    Stage(S::EShLangRayGen) | Stage(S::EShLangClosestHit) | Stage(S::EShLangMiss);
constexpr auto                     kCallableStages = kTraceStages | Stage(S::EShLangCallable);
constexpr std::initializer_list<T> kTrace          = {
    T::ACCELERATION,
    T::UINT,
    T::UINT,
    T::UINT,
    T::UINT,
    T::UINT,
    T::FLOAT3,
    T::FLOAT,
    T::FLOAT3,
    T::FLOAT,
    T::INT,
};
constexpr std::initializer_list<T> kTraceMotion = {
    T::ACCELERATION,
    T::UINT,
    T::UINT,
    T::UINT,
    T::UINT,
    T::UINT,
    T::FLOAT3,
    T::FLOAT,
    T::FLOAT3,
    T::FLOAT,
    T::FLOAT,
    T::INT,
};

/**
 * @brief One named ray intrinsic and its fixed source-language signature.
 */
struct RayBuiltin {
    /**
     * @brief Exact source identifier.
     */
    std::string_view name_;

    /**
     * @brief Semantic operation emitted for the call.
     */
    O op_;

    /**
     * @brief Returned value shape.
     */
    T result_;

    /**
     * @brief Ordered operand shapes, including any fixed-size output array.
     */
    std::initializer_list<T> operands_;

    /**
     * @brief Required stage mask, or zero when available in any shader stage.
     */
    unsigned stages_;

    /**
     * @brief Extension required by this signature, or zero for the core ray family.
     */
    ParserExtensions extension_ = 0;

    /**
     * @brief Index of the writable array operand, or zero when no output is declared.
     */
    unsigned output_ = 0;
};

/**
 * @brief Exact signatures for the EXT and NV ray entry points.
 */
constexpr RayBuiltin kRayBuiltins[] = {
    {"executeCallableEXT", O::EOpExecuteCallableKHR, T::VOID, {T::UINT, T::INT}, kCallableStages},
    {"executeCallableNV", O::EOpExecuteCallableNV, T::VOID, {T::UINT, T::INT}, kCallableStages},
    {"ignoreIntersectionNV", O::EOpIgnoreIntersectionNV, T::VOID, {}, Stage(S::EShLangAnyHit)},
    {"rayQueryConfirmIntersectionEXT", O::EOpRayQueryConfirmIntersection, T::VOID, {T::QUERY}, 0},
    {"rayQueryGenerateIntersectionEXT",
     O::EOpRayQueryGenerateIntersection,
     T::VOID,
     {T::QUERY, T::FLOAT},
     0},
    {"rayQueryGetIntersectionBarycentricsEXT",
     O::EOpRayQueryGetIntersectionBarycentrics,
     T::FLOAT2,
     {T::QUERY, T::BOOL},
     0},
    {"rayQueryGetIntersectionCandidateAABBOpaqueEXT",
     O::EOpRayQueryGetIntersectionCandidateAABBOpaque,
     T::BOOL,
     {T::QUERY},
     0},
    {"rayQueryGetIntersectionClusterIdNV",
     O::EOpRayQueryGetIntersectionClusterIdNV,
     T::INT,
     {T::QUERY, T::BOOL},
     0},
    {"rayQueryGetIntersectionFrontFaceEXT",
     O::EOpRayQueryGetIntersectionFrontFace,
     T::BOOL,
     {T::QUERY, T::BOOL},
     0},
    {"rayQueryGetIntersectionGeometryIndexEXT",
     O::EOpRayQueryGetIntersectionGeometryIndex,
     T::INT,
     {T::QUERY, T::BOOL},
     0},
    {"rayQueryGetIntersectionInstanceCustomIndexEXT",
     O::EOpRayQueryGetIntersectionInstanceCustomIndex,
     T::INT,
     {T::QUERY, T::BOOL},
     0},
    {"rayQueryGetIntersectionInstanceIdEXT",
     O::EOpRayQueryGetIntersectionInstanceId,
     T::INT,
     {T::QUERY, T::BOOL},
     0},
    {"rayQueryGetIntersectionInstanceShaderBindingTableRecordOffsetEXT",
     O::EOpRayQueryGetIntersectionInstanceShaderBindingTableRecordOffset,
     T::UINT,
     {T::QUERY, T::BOOL},
     0},
    {"rayQueryGetIntersectionLSSHitValueNV",
     O::EOpRayQueryGetIntersectionLSSHitValueNV,
     T::FLOAT,
     {T::QUERY, T::BOOL},
     0},
    {"rayQueryGetIntersectionLSSPositionsNV",
     O::EOpRayQueryGetIntersectionLSSPositionsNV,
     T::VOID,
     {T::QUERY, T::BOOL, T::FLOAT3_ARRAY2},
     0},
    {"rayQueryGetIntersectionLSSRadiiNV",
     O::EOpRayQueryGetIntersectionLSSRadiiNV,
     T::VOID,
     {T::QUERY, T::BOOL, T::FLOAT_ARRAY2},
     0},
    {"rayQueryGetIntersectionObjectRayDirectionEXT",
     O::EOpRayQueryGetIntersectionObjectRayDirection,
     T::FLOAT3,
     {T::QUERY, T::BOOL},
     0},
    {"rayQueryGetIntersectionObjectRayOriginEXT",
     O::EOpRayQueryGetIntersectionObjectRayOrigin,
     T::FLOAT3,
     {T::QUERY, T::BOOL},
     0},
    {"rayQueryGetIntersectionObjectToWorldEXT",
     O::EOpRayQueryGetIntersectionObjectToWorld,
     T::FLOAT4_BY_3,
     {T::QUERY, T::BOOL},
     0},
    {"rayQueryGetIntersectionPrimitiveIndexEXT",
     O::EOpRayQueryGetIntersectionPrimitiveIndex,
     T::INT,
     {T::QUERY, T::BOOL},
     0},
    {"rayQueryGetIntersectionSpherePositionNV",
     O::EOpRayQueryGetIntersectionSpherePositionNV,
     T::FLOAT3,
     {T::QUERY, T::BOOL},
     0},
    {"rayQueryGetIntersectionSphereRadiusNV",
     O::EOpRayQueryGetIntersectionSphereRadiusNV,
     T::FLOAT,
     {T::QUERY, T::BOOL},
     0},
    {"rayQueryGetIntersectionTEXT",
     O::EOpRayQueryGetIntersectionT,
     T::FLOAT,
     {T::QUERY, T::BOOL},
     0},
    {"rayQueryGetIntersectionTriangleVertexPositionsEXT",
     O::EOpRayQueryGetIntersectionTriangleVertexPositionsEXT,
     T::VOID,
     {T::QUERY, T::BOOL, T::FLOAT3_ARRAY3},
     0},
    {"rayQueryGetIntersectionTypeEXT",
     O::EOpRayQueryGetIntersectionType,
     T::UINT,
     {T::QUERY, T::BOOL},
     0},
    {"rayQueryGetIntersectionWorldToObjectEXT",
     O::EOpRayQueryGetIntersectionWorldToObject,
     T::FLOAT4_BY_3,
     {T::QUERY, T::BOOL},
     0},
    {"rayQueryGetRayFlagsEXT", O::EOpRayQueryGetRayFlags, T::UINT, {T::QUERY}, 0},
    {"rayQueryGetRayTMinEXT", O::EOpRayQueryGetRayTMin, T::FLOAT, {T::QUERY}, 0},
    {"rayQueryGetWorldRayDirectionEXT",
     O::EOpRayQueryGetWorldRayDirection,
     T::FLOAT3,
     {T::QUERY},
     0},
    {"rayQueryGetWorldRayOriginEXT", O::EOpRayQueryGetWorldRayOrigin, T::FLOAT3, {T::QUERY}, 0},
    {"rayQueryInitializeEXT",
     O::EOpRayQueryInitialize,
     T::VOID,
     {T::QUERY, T::ACCELERATION, T::UINT, T::UINT, T::FLOAT3, T::FLOAT, T::FLOAT3, T::FLOAT},
     0},
    {"rayQueryIsLSSHitNV", O::EOpRayQueryIsLSSHitNV, T::BOOL, {T::QUERY, T::BOOL}, 0},
    {"rayQueryIsSphereHitNV", O::EOpRayQueryIsSphereHitNV, T::BOOL, {T::QUERY, T::BOOL}, 0},
    {"rayQueryProceedEXT", O::EOpRayQueryProceed, T::BOOL, {T::QUERY}, 0},
    {"rayQueryTerminateEXT", O::EOpRayQueryTerminate, T::VOID, {T::QUERY}, 0},
    {"reportIntersectionEXT",
     O::EOpReportIntersection,
     T::BOOL,
     {T::FLOAT, T::UINT},
     Stage(S::EShLangIntersect)},
    {"reportIntersectionNV",
     O::EOpReportIntersection,
     T::BOOL,
     {T::FLOAT, T::UINT},
     Stage(S::EShLangIntersect)},
    {"terminateRayNV", O::EOpTerminateRayNV, T::VOID, {}, Stage(S::EShLangAnyHit)},
    {"traceNV", O::EOpTraceNV, T::VOID, kTrace, kTraceStages},
    {"traceRayEXT", O::EOpTraceKHR, T::VOID, kTrace, kTraceStages},
    {"traceRayMotionNV", O::EOpTraceRayMotionNV, T::VOID, kTraceMotion, kTraceStages},
};

constexpr auto kMicroTriangleStages =
    Stage(S::EShLangCompute) | Stage(S::EShLangMesh) | Stage(S::EShLangRayGen);

/**
 * @brief NV micro-triangle fetches and hit-object operations in spelling and arity order.
 */
constexpr RayBuiltin kExtendedRayBuiltins[] = {
    {"fetchMicroTriangleVertexBarycentricNV",
     O::EOpFetchMicroTriangleVertexBarycentricNV,
     T::FLOAT2,
     {T::ACCELERATION, T::INT, T::INT, T::INT, T::INT2},
     kMicroTriangleStages,
     NV_DISPLACEMENT_MICROMAP,
     0},
    {"fetchMicroTriangleVertexPositionNV",
     O::EOpFetchMicroTriangleVertexPositionNV,
     T::FLOAT3,
     {T::ACCELERATION, T::INT, T::INT, T::INT, T::INT2},
     kMicroTriangleStages,
     NV_DISPLACEMENT_MICROMAP,
     0},
    {"hitObjectExecuteShaderNV",
     O::EOpHitObjectExecuteShaderNV,
     T::VOID,
     {T::HIT_OBJECT, T::INT},
     kTraceStages,
     NV_SHADER_INVOCATION_REORDER,
     0},
    {"hitObjectGetAttributesNV",
     O::EOpHitObjectGetAttributesNV,
     T::VOID,
     {T::HIT_OBJECT, T::INT},
     kTraceStages,
     NV_SHADER_INVOCATION_REORDER,
     0},
    {"hitObjectGetClusterIdNV",
     O::EOpHitObjectGetClusterIdNV,
     T::INT,
     {T::HIT_OBJECT},
     kTraceStages,
     NV_CLUSTER_ACCELERATION_STRUCTURE,
     0},
    {"hitObjectGetCurrentTimeNV",
     O::EOpHitObjectGetCurrentTimeNV,
     T::FLOAT,
     {T::HIT_OBJECT},
     kTraceStages,
     NV_SHADER_INVOCATION_REORDER,
     0},
    {"hitObjectGetGeometryIndexNV",
     O::EOpHitObjectGetGeometryIndexNV,
     T::INT,
     {T::HIT_OBJECT},
     kTraceStages,
     NV_SHADER_INVOCATION_REORDER,
     0},
    {"hitObjectGetHitKindNV",
     O::EOpHitObjectGetHitKindNV,
     T::UINT,
     {T::HIT_OBJECT},
     kTraceStages,
     NV_SHADER_INVOCATION_REORDER,
     0},
    {"hitObjectGetInstanceCustomIndexNV",
     O::EOpHitObjectGetInstanceCustomIndexNV,
     T::INT,
     {T::HIT_OBJECT},
     kTraceStages,
     NV_SHADER_INVOCATION_REORDER,
     0},
    {"hitObjectGetInstanceIdNV",
     O::EOpHitObjectGetInstanceIdNV,
     T::INT,
     {T::HIT_OBJECT},
     kTraceStages,
     NV_SHADER_INVOCATION_REORDER,
     0},
    {"hitObjectGetLSSPositionsNV",
     O::EOpHitObjectGetLSSPositionsNV,
     T::VOID,
     {T::HIT_OBJECT, T::FLOAT3_ARRAY2},
     kTraceStages,
     NV_LINEAR_SWEPT_SPHERES,
     1},
    {"hitObjectGetLSSRadiiNV",
     O::EOpHitObjectGetLSSRadiiNV,
     T::VOID,
     {T::HIT_OBJECT, T::FLOAT_ARRAY2},
     kTraceStages,
     NV_LINEAR_SWEPT_SPHERES,
     1},
    {"hitObjectGetObjectRayDirectionNV",
     O::EOpHitObjectGetObjectRayDirectionNV,
     T::FLOAT3,
     {T::HIT_OBJECT},
     kTraceStages,
     NV_SHADER_INVOCATION_REORDER,
     0},
    {"hitObjectGetObjectRayOriginNV",
     O::EOpHitObjectGetObjectRayOriginNV,
     T::FLOAT3,
     {T::HIT_OBJECT},
     kTraceStages,
     NV_SHADER_INVOCATION_REORDER,
     0},
    {"hitObjectGetObjectToWorldNV",
     O::EOpHitObjectGetObjectToWorldNV,
     T::FLOAT4_BY_3,
     {T::HIT_OBJECT},
     kTraceStages,
     NV_SHADER_INVOCATION_REORDER,
     0},
    {"hitObjectGetPrimitiveIndexNV",
     O::EOpHitObjectGetPrimitiveIndexNV,
     T::INT,
     {T::HIT_OBJECT},
     kTraceStages,
     NV_SHADER_INVOCATION_REORDER,
     0},
    {"hitObjectGetRayTMaxNV",
     O::EOpHitObjectGetRayTMaxNV,
     T::FLOAT,
     {T::HIT_OBJECT},
     kTraceStages,
     NV_SHADER_INVOCATION_REORDER,
     0},
    {"hitObjectGetRayTMinNV",
     O::EOpHitObjectGetRayTMinNV,
     T::FLOAT,
     {T::HIT_OBJECT},
     kTraceStages,
     NV_SHADER_INVOCATION_REORDER,
     0},
    {"hitObjectGetShaderBindingTableRecordIndexNV",
     O::EOpHitObjectGetShaderBindingTableRecordIndexNV,
     T::UINT,
     {T::HIT_OBJECT},
     kTraceStages,
     NV_SHADER_INVOCATION_REORDER,
     0},
    {"hitObjectGetShaderRecordBufferHandleNV",
     O::EOpHitObjectGetShaderRecordBufferHandleNV,
     T::UINT2,
     {T::HIT_OBJECT},
     kTraceStages,
     NV_SHADER_INVOCATION_REORDER,
     0},
    {"hitObjectGetSpherePositionNV",
     O::EOpHitObjectGetSpherePositionNV,
     T::FLOAT3,
     {T::HIT_OBJECT},
     kTraceStages,
     NV_LINEAR_SWEPT_SPHERES,
     0},
    {"hitObjectGetSphereRadiusNV",
     O::EOpHitObjectGetSphereRadiusNV,
     T::FLOAT,
     {T::HIT_OBJECT},
     kTraceStages,
     NV_LINEAR_SWEPT_SPHERES,
     0},
    {"hitObjectGetWorldRayDirectionNV",
     O::EOpHitObjectGetWorldRayDirectionNV,
     T::FLOAT3,
     {T::HIT_OBJECT},
     kTraceStages,
     NV_SHADER_INVOCATION_REORDER,
     0},
    {"hitObjectGetWorldRayOriginNV",
     O::EOpHitObjectGetWorldRayOriginNV,
     T::FLOAT3,
     {T::HIT_OBJECT},
     kTraceStages,
     NV_SHADER_INVOCATION_REORDER,
     0},
    {"hitObjectGetWorldToObjectNV",
     O::EOpHitObjectGetWorldToObjectNV,
     T::FLOAT4_BY_3,
     {T::HIT_OBJECT},
     kTraceStages,
     NV_SHADER_INVOCATION_REORDER,
     0},
    {"hitObjectIsEmptyNV",
     O::EOpHitObjectIsEmptyNV,
     T::BOOL,
     {T::HIT_OBJECT},
     kTraceStages,
     NV_SHADER_INVOCATION_REORDER,
     0},
    {"hitObjectIsHitNV",
     O::EOpHitObjectIsHitNV,
     T::BOOL,
     {T::HIT_OBJECT},
     kTraceStages,
     NV_SHADER_INVOCATION_REORDER,
     0},
    {"hitObjectIsLSSHitNV",
     O::EOpHitObjectIsLSSHitNV,
     T::BOOL,
     {T::HIT_OBJECT},
     kTraceStages,
     NV_LINEAR_SWEPT_SPHERES,
     0},
    {"hitObjectIsMissNV",
     O::EOpHitObjectIsMissNV,
     T::BOOL,
     {T::HIT_OBJECT},
     kTraceStages,
     NV_SHADER_INVOCATION_REORDER,
     0},
    {"hitObjectIsSphereHitNV",
     O::EOpHitObjectIsSphereHitNV,
     T::BOOL,
     {T::HIT_OBJECT},
     kTraceStages,
     NV_LINEAR_SWEPT_SPHERES,
     0},
    {"hitObjectRecordEmptyNV",
     O::EOpHitObjectRecordEmptyNV,
     T::VOID,
     {T::HIT_OBJECT},
     kTraceStages,
     NV_SHADER_INVOCATION_REORDER,
     0},
    {"hitObjectRecordHitMotionNV",
     O::EOpHitObjectRecordHitMotionNV,
     T::VOID,
     {T::HIT_OBJECT,
      T::ACCELERATION,
      T::INT,
      T::INT,
      T::INT,
      T::UINT,
      T::UINT,
      T::UINT,
      T::FLOAT3,
      T::FLOAT,
      T::FLOAT3,
      T::FLOAT,
      T::FLOAT,
      T::INT},
     kTraceStages,
     NV_SHADER_INVOCATION_REORDER,
     0},
    {"hitObjectRecordHitNV",
     O::EOpHitObjectRecordHitNV,
     T::VOID,
     {T::HIT_OBJECT,
      T::ACCELERATION,
      T::INT,
      T::INT,
      T::INT,
      T::UINT,
      T::UINT,
      T::UINT,
      T::FLOAT3,
      T::FLOAT,
      T::FLOAT3,
      T::FLOAT,
      T::INT},
     kTraceStages,
     NV_SHADER_INVOCATION_REORDER,
     0},
    {"hitObjectRecordHitWithIndexMotionNV",
     O::EOpHitObjectRecordHitWithIndexMotionNV,
     T::VOID,
     {T::HIT_OBJECT,
      T::ACCELERATION,
      T::INT,
      T::INT,
      T::INT,
      T::UINT,
      T::UINT,
      T::FLOAT3,
      T::FLOAT,
      T::FLOAT3,
      T::FLOAT,
      T::FLOAT,
      T::INT},
     kTraceStages,
     NV_SHADER_INVOCATION_REORDER,
     0},
    {"hitObjectRecordHitWithIndexNV",
     O::EOpHitObjectRecordHitWithIndexNV,
     T::VOID,
     {T::HIT_OBJECT,
      T::ACCELERATION,
      T::INT,
      T::INT,
      T::INT,
      T::UINT,
      T::UINT,
      T::FLOAT3,
      T::FLOAT,
      T::FLOAT3,
      T::FLOAT,
      T::INT},
     kTraceStages,
     NV_SHADER_INVOCATION_REORDER,
     0},
    {"hitObjectRecordMissMotionNV",
     O::EOpHitObjectRecordMissMotionNV,
     T::VOID,
     {T::HIT_OBJECT, T::UINT, T::FLOAT3, T::FLOAT, T::FLOAT3, T::FLOAT, T::FLOAT},
     kTraceStages,
     NV_SHADER_INVOCATION_REORDER,
     0},
    {"hitObjectRecordMissNV",
     O::EOpHitObjectRecordMissNV,
     T::VOID,
     {T::HIT_OBJECT, T::UINT, T::FLOAT3, T::FLOAT, T::FLOAT3, T::FLOAT},
     kTraceStages,
     NV_SHADER_INVOCATION_REORDER,
     0},
    {"hitObjectTraceRayMotionNV",
     O::EOpHitObjectTraceRayMotionNV,
     T::VOID,
     {T::HIT_OBJECT,
      T::ACCELERATION,
      T::UINT,
      T::UINT,
      T::UINT,
      T::UINT,
      T::UINT,
      T::FLOAT3,
      T::FLOAT,
      T::FLOAT3,
      T::FLOAT,
      T::FLOAT,
      T::INT},
     kTraceStages,
     NV_SHADER_INVOCATION_REORDER,
     0},
    {"hitObjectTraceRayNV",
     O::EOpHitObjectTraceRayNV,
     T::VOID,
     {T::HIT_OBJECT,
      T::ACCELERATION,
      T::UINT,
      T::UINT,
      T::UINT,
      T::UINT,
      T::UINT,
      T::FLOAT3,
      T::FLOAT,
      T::FLOAT3,
      T::FLOAT,
      T::INT},
     kTraceStages,
     NV_SHADER_INVOCATION_REORDER,
     0},
    {"reorderThreadNV",
     O::EOpReorderThreadNV,
     T::VOID,
     {T::HIT_OBJECT},
     Stage(S::EShLangRayGen),
     NV_SHADER_INVOCATION_REORDER,
     0},
    {"reorderThreadNV",
     O::EOpReorderThreadNV,
     T::VOID,
     {T::UINT, T::UINT},
     Stage(S::EShLangRayGen),
     NV_SHADER_INVOCATION_REORDER,
     0},
    {"reorderThreadNV",
     O::EOpReorderThreadNV,
     T::VOID,
     {T::HIT_OBJECT, T::UINT, T::UINT},
     Stage(S::EShLangRayGen),
     NV_SHADER_INVOCATION_REORDER,
     0},
};

static_assert([] {
    for (std::size_t i = 1; i < std::size(kExtendedRayBuiltins); ++i) {
        const auto& previous = kExtendedRayBuiltins[i - 1];
        const auto& next     = kExtendedRayBuiltins[i];
        if (previous.name_ > next.name_ ||
            (previous.name_ == next.name_ && previous.operands_.size() >= next.operands_.size())) {
            return false;
        }
    }
    return true;
}());

static_assert([] {
    for (std::size_t i = 1; i < std::size(kRayBuiltins); ++i) {
        if (kRayBuiltins[i - 1].name_ >= kRayBuiltins[i].name_) {
            return false;
        }
    }
    return true;
}());

/**
 * @brief Bounds the stack storage used only when a ray call needs argument promotions.
 */
constexpr std::size_t kMaxRayOperands = [] {
    const auto max_arity = [](const auto& table) {
        std::size_t limit = 0;
        for (const auto& signature : table) {
            limit = std::max(limit, signature.operands_.size());
        }
        return limit;
    };
    return std::max(max_arity(kRayBuiltins), max_arity(kExtendedRayBuiltins));
}();

}

/**
 * @brief Selects the ray operation and converts only compatible non-array inputs.
 * @param call Call containing the original operand nodes.
 * @param extensions Numeric extensions in scope at the call site.
 * @return Whether the call resolved to a ray intrinsic.
 */
bool ParserState::ResolveRayBuiltin(IrAggregate& call, ParserExtensions extensions) {
    constexpr auto extended_families = NV_DISPLACEMENT_MICROMAP | NV_LINEAR_SWEPT_SPHERES |
                                       NV_CLUSTER_ACCELERATION_STRUCTURE |
                                       NV_SHADER_INVOCATION_REORDER;
    const auto name     = std::string_view(call.name_);
    const bool extended = (extensions & extended_families) != 0 &&
                          (name.substr(0, 9) == "hitObject" ||
                           name.substr(0, 18) == "fetchMicroTriangle" || name == "reorderThreadNV");
    if (essl_ || language_version_ < 460 ||
        (!extended && name.substr(0, 8) != "rayQuery" && name.substr(0, 5) != "trace" &&
         name.substr(0, 15) != "executeCallable" && name.substr(0, 18) != "reportIntersection" &&
         name != "ignoreIntersectionNV" && name != "terminateRayNV")) {
        return false;
    }

    const auto* begin = extended ? std::begin(kExtendedRayBuiltins) : std::begin(kRayBuiltins);
    const auto* end   = extended ? std::end(kExtendedRayBuiltins) : std::end(kRayBuiltins);
    const auto* entry = std::lower_bound(
        begin, end, name, [](const RayBuiltin& builtin, std::string_view spelling) {
            return builtin.name_ < spelling;
        });
    if (entry == end || entry->name_ != name ||
        (entry->extension_ != 0 && (extensions & entry->extension_) == 0) ||
        (entry->stages_ != 0 && (entry->stages_ & Stage(stage_)) == 0)) {
        return false;
    }

    const auto* operand = call.GetChild()->GetSibling();
    if (name == "reorderThreadNV") {
        // The three overloads have different arities. The signatures are stored in that order.
        unsigned arity = 0;
        for (const auto* item = operand; item != nullptr && arity < 4; item = item->GetSibling()) {
            ++arity;
        }
        if (arity < 1 || arity > 3) {
            return false;
        }
        entry += arity - 1;
    }
    std::array<B, kMaxRayOperands> components;
    unsigned                       count   = 0;
    bool                           promote = false;
    for (const auto shape : entry->operands_) {
        if (operand == nullptr) {
            return false;
        }
        const auto& type                        = static_cast<const IrTyped&>(*operand).type_;
        const auto [basic, width, rows, extent] = kShapes[static_cast<unsigned>(shape)];
        const auto* array                       = type.array_sizes_;
        if (type.vector_size_ != width || type.matrix_rows_ != 0 || rows != 0 ||
            type.matrix_cols_ != 0 || type.vector1_ || type.coopvec_nv_ ||
            (extent == 0 ? array != nullptr
                         : array == nullptr || array->sizes_.size() != 1 ||
                               array->sizes_.front().size_ != extent)) {
            return false;
        }
        if (type.basic_type_ != basic) {
            if (extent != 0 || !CanPromoteNumeric(type.basic_type_, basic, extensions)) {
                return false;
            }
            promote = true;
        }
        components[count++] = basic;
        operand             = operand->GetSibling();
    }
    if (operand != nullptr) {
        return false;
    }

    if (promote) {
        ConvertCallArguments(call, components.data(), count, extensions);
    }
    const auto [basic, width, rows, extent] = kShapes[static_cast<unsigned>(entry->result_)];
    call.op_                                = entry->op_;
    call.type_.basic_type_                  = basic;
    call.type_.vector_size_                 = rows == 0 ? width : 0;
    call.type_.matrix_cols_                 = rows == 0 ? 0 : width;
    call.type_.matrix_rows_                 = rows;
    if (entry->output_ != 0) {
        call.builtin_output_argument_ = entry->output_;
    }
    return true;
}

}
