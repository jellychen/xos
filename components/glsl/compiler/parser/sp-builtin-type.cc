/**
 * @file sp-builtin-type.cc
 * @brief Maps lexer decisions to scalar, vector, matrix and opaque type metadata.
 */

#include "sp-state.h"

namespace GLSL {

namespace {

using K = LexTokenKind;
using B = IrBasicType;
using D = IrSamplerDim;

/**
 * @brief Compact rule for one built-in type. Unassigned entries are ordinary tokens.
 */
struct BuiltinTypeRule {
    /**
     * @brief Source token that selects this rule.
     */
    K keyword_ = K::END_OF_INPUT;

    /**
     * @brief Principal scalar or opaque type.
     */
    B basic_ = B::EbtNumTypes;

    /**
     * @brief Vector component count.
     */
    std::uint8_t vector_ = 1;

    /**
     * @brief Matrix dimensions, or zero for nonmatrix types.
     */
    std::uint8_t cols_ = 0, rows_ = 0;

    /**
     * @brief Component type for opaque sampler and image operations.
     */
    B sampler_ = B::EbtVoid;

    /**
     * @brief Sampler or image dimensionality.
     */
    D dim_ = D::EsdNone;

    /**
     * @brief Opaque type modifiers from the reference grammar.
     */
    unsigned flags_ = 0;
};

enum TypeFeature : unsigned {
    ARRAYED      = 1 << 0,
    SHADOW       = 1 << 1,
    MULTISAMPLED = 1 << 2,
    IMAGE        = 1 << 3,
    COMBINED     = 1 << 4,
    PURE         = 1 << 5,
    EXTERNAL     = 1 << 6,
    YUV          = 1 << 7,
    COOPMAT_NV   = 1 << 8,
    COOPMAT_KHR  = 1 << 9,
    COOPVEC_NV   = 1 << 10,
    TENSOR_ARM   = 1 << 11,
};

/**
 * @brief One row per built-in type from the checked-in reference grammar.
 */
constexpr BuiltinTypeRule kDeclaredTypes[] = {
    // clang-format off
    // BEGIN GENERATED TYPES
    {  K::KW_ACCELERATION_STRUCTURE_EXT,      B::EbtAccStruct, 1, 0, 0,    B::EbtVoid,          D::EsdNone,                                 0},
    {   K::KW_ACCELERATION_STRUCTURE_NV,      B::EbtAccStruct, 1, 0, 0,    B::EbtVoid,          D::EsdNone,                                 0},
    {                 K::KW_ATOMIC_UINT,     B::EbtAtomicUint, 1, 0, 0,    B::EbtVoid,          D::EsdNone,                                 0},
    {              K::KW_ATTACHMENT_EXT,        B::EbtSampler, 1, 0, 0,   B::EbtFloat, D::EsdAttachmentEXT,                             IMAGE},
    {                    K::KW_BF16VEC2,       B::EbtBFloat16, 2, 0, 0,    B::EbtVoid,          D::EsdNone,                                 0},
    {                    K::KW_BF16VEC3,       B::EbtBFloat16, 3, 0, 0,    B::EbtVoid,          D::EsdNone,                                 0},
    {                    K::KW_BF16VEC4,       B::EbtBFloat16, 4, 0, 0,    B::EbtVoid,          D::EsdNone,                                 0},
    {                  K::KW_BFLOAT16_T,       B::EbtBFloat16, 1, 0, 0,    B::EbtVoid,          D::EsdNone,                                 0},
    {                        K::KW_BOOL,           B::EbtBool, 1, 0, 0,    B::EbtVoid,          D::EsdNone,                                 0},
    {                      K::KW_BVEC_2,           B::EbtBool, 2, 0, 0,    B::EbtVoid,          D::EsdNone,                                 0},
    {                      K::KW_BVEC_3,           B::EbtBool, 3, 0, 0,    B::EbtVoid,          D::EsdNone,                                 0},
    {                      K::KW_BVEC_4,           B::EbtBool, 4, 0, 0,    B::EbtVoid,          D::EsdNone,                                 0},
    {                     K::KW_COOPMAT,        B::EbtCoopmat, 1, 0, 0,    B::EbtVoid,          D::EsdNone,                       COOPMAT_KHR},
    {                  K::KW_COOPVEC_NV,      B::EbtCoopvecNV, 1, 0, 0,    B::EbtVoid,          D::EsdNone,                        COOPVEC_NV},
    {                      K::KW_DMAT_2,         B::EbtDouble, 1, 2, 2,    B::EbtVoid,          D::EsdNone,                                 0},
    {                   K::KW_DMAT_2X_2,         B::EbtDouble, 1, 2, 2,    B::EbtVoid,          D::EsdNone,                                 0},
    {                   K::KW_DMAT_2X_3,         B::EbtDouble, 1, 2, 3,    B::EbtVoid,          D::EsdNone,                                 0},
    {                   K::KW_DMAT_2X_4,         B::EbtDouble, 1, 2, 4,    B::EbtVoid,          D::EsdNone,                                 0},
    {                      K::KW_DMAT_3,         B::EbtDouble, 1, 3, 3,    B::EbtVoid,          D::EsdNone,                                 0},
    {                   K::KW_DMAT_3X_2,         B::EbtDouble, 1, 3, 2,    B::EbtVoid,          D::EsdNone,                                 0},
    {                   K::KW_DMAT_3X_3,         B::EbtDouble, 1, 3, 3,    B::EbtVoid,          D::EsdNone,                                 0},
    {                   K::KW_DMAT_3X_4,         B::EbtDouble, 1, 3, 4,    B::EbtVoid,          D::EsdNone,                                 0},
    {                      K::KW_DMAT_4,         B::EbtDouble, 1, 4, 4,    B::EbtVoid,          D::EsdNone,                                 0},
    {                   K::KW_DMAT_4X_2,         B::EbtDouble, 1, 4, 2,    B::EbtVoid,          D::EsdNone,                                 0},
    {                   K::KW_DMAT_4X_3,         B::EbtDouble, 1, 4, 3,    B::EbtVoid,          D::EsdNone,                                 0},
    {                   K::KW_DMAT_4X_4,         B::EbtDouble, 1, 4, 4,    B::EbtVoid,          D::EsdNone,                                 0},
    {                      K::KW_DOUBLE,         B::EbtDouble, 1, 0, 0,    B::EbtVoid,          D::EsdNone,                                 0},
    {                      K::KW_DVEC_2,         B::EbtDouble, 2, 0, 0,    B::EbtVoid,          D::EsdNone,                                 0},
    {                      K::KW_DVEC_3,         B::EbtDouble, 3, 0, 0,    B::EbtVoid,          D::EsdNone,                                 0},
    {                      K::KW_DVEC_4,         B::EbtDouble, 4, 0, 0,    B::EbtVoid,          D::EsdNone,                                 0},
    {                 K::KW_F16IMAGE1_D,        B::EbtSampler, 1, 0, 0, B::EbtFloat16,            D::Esd1D,                             IMAGE},
    {           K::KW_F16IMAGE1_D_ARRAY,        B::EbtSampler, 1, 0, 0, B::EbtFloat16,            D::Esd1D,                   IMAGE | ARRAYED},
    {                 K::KW_F16IMAGE2_D,        B::EbtSampler, 1, 0, 0, B::EbtFloat16,            D::Esd2D,                             IMAGE},
    {               K::KW_F16IMAGE2_DMS,        B::EbtSampler, 1, 0, 0, B::EbtFloat16,            D::Esd2D,              IMAGE | MULTISAMPLED},
    {         K::KW_F16IMAGE2_DMS_ARRAY,        B::EbtSampler, 1, 0, 0, B::EbtFloat16,            D::Esd2D,    IMAGE | ARRAYED | MULTISAMPLED},
    {           K::KW_F16IMAGE2_D_ARRAY,        B::EbtSampler, 1, 0, 0, B::EbtFloat16,            D::Esd2D,                   IMAGE | ARRAYED},
    {            K::KW_F16IMAGE2_D_RECT,        B::EbtSampler, 1, 0, 0, B::EbtFloat16,          D::EsdRect,                             IMAGE},
    {                 K::KW_F16IMAGE3_D,        B::EbtSampler, 1, 0, 0, B::EbtFloat16,            D::Esd3D,                             IMAGE},
    {             K::KW_F16IMAGE_BUFFER,        B::EbtSampler, 1, 0, 0, B::EbtFloat16,        D::EsdBuffer,                             IMAGE},
    {               K::KW_F16IMAGE_CUBE,        B::EbtSampler, 1, 0, 0, B::EbtFloat16,          D::EsdCube,                             IMAGE},
    {         K::KW_F16IMAGE_CUBE_ARRAY,        B::EbtSampler, 1, 0, 0, B::EbtFloat16,          D::EsdCube,                   IMAGE | ARRAYED},
    {                     K::KW_F16MAT2,        B::EbtFloat16, 1, 2, 2,    B::EbtVoid,          D::EsdNone,                                 0},
    {                   K::KW_F16MAT2X2,        B::EbtFloat16, 1, 2, 2,    B::EbtVoid,          D::EsdNone,                                 0},
    {                   K::KW_F16MAT2X3,        B::EbtFloat16, 1, 2, 3,    B::EbtVoid,          D::EsdNone,                                 0},
    {                   K::KW_F16MAT2X4,        B::EbtFloat16, 1, 2, 4,    B::EbtVoid,          D::EsdNone,                                 0},
    {                     K::KW_F16MAT3,        B::EbtFloat16, 1, 3, 3,    B::EbtVoid,          D::EsdNone,                                 0},
    {                   K::KW_F16MAT3X2,        B::EbtFloat16, 1, 3, 2,    B::EbtVoid,          D::EsdNone,                                 0},
    {                   K::KW_F16MAT3X3,        B::EbtFloat16, 1, 3, 3,    B::EbtVoid,          D::EsdNone,                                 0},
    {                   K::KW_F16MAT3X4,        B::EbtFloat16, 1, 3, 4,    B::EbtVoid,          D::EsdNone,                                 0},
    {                     K::KW_F16MAT4,        B::EbtFloat16, 1, 4, 4,    B::EbtVoid,          D::EsdNone,                                 0},
    {                   K::KW_F16MAT4X2,        B::EbtFloat16, 1, 4, 2,    B::EbtVoid,          D::EsdNone,                                 0},
    {                   K::KW_F16MAT4X3,        B::EbtFloat16, 1, 4, 3,    B::EbtVoid,          D::EsdNone,                                 0},
    {                   K::KW_F16MAT4X4,        B::EbtFloat16, 1, 4, 4,    B::EbtVoid,          D::EsdNone,                                 0},
    {               K::KW_F16SAMPLER1_D,        B::EbtSampler, 1, 0, 0, B::EbtFloat16,            D::Esd1D,                          COMBINED},
    {         K::KW_F16SAMPLER1_D_ARRAY,        B::EbtSampler, 1, 0, 0, B::EbtFloat16,            D::Esd1D,                COMBINED | ARRAYED},
    {  K::KW_F16SAMPLER1_D_ARRAY_SHADOW,        B::EbtSampler, 1, 0, 0, B::EbtFloat16,            D::Esd1D,       COMBINED | ARRAYED | SHADOW},
    {        K::KW_F16SAMPLER1_D_SHADOW,        B::EbtSampler, 1, 0, 0, B::EbtFloat16,            D::Esd1D,                 COMBINED | SHADOW},
    {               K::KW_F16SAMPLER2_D,        B::EbtSampler, 1, 0, 0, B::EbtFloat16,            D::Esd2D,                          COMBINED},
    {             K::KW_F16SAMPLER2_DMS,        B::EbtSampler, 1, 0, 0, B::EbtFloat16,            D::Esd2D,           COMBINED | MULTISAMPLED},
    {       K::KW_F16SAMPLER2_DMS_ARRAY,        B::EbtSampler, 1, 0, 0, B::EbtFloat16,            D::Esd2D, COMBINED | ARRAYED | MULTISAMPLED},
    {         K::KW_F16SAMPLER2_D_ARRAY,        B::EbtSampler, 1, 0, 0, B::EbtFloat16,            D::Esd2D,                COMBINED | ARRAYED},
    {  K::KW_F16SAMPLER2_D_ARRAY_SHADOW,        B::EbtSampler, 1, 0, 0, B::EbtFloat16,            D::Esd2D,       COMBINED | ARRAYED | SHADOW},
    {          K::KW_F16SAMPLER2_D_RECT,        B::EbtSampler, 1, 0, 0, B::EbtFloat16,          D::EsdRect,                          COMBINED},
    {   K::KW_F16SAMPLER2_D_RECT_SHADOW,        B::EbtSampler, 1, 0, 0, B::EbtFloat16,          D::EsdRect,                 COMBINED | SHADOW},
    {        K::KW_F16SAMPLER2_D_SHADOW,        B::EbtSampler, 1, 0, 0, B::EbtFloat16,            D::Esd2D,                 COMBINED | SHADOW},
    {               K::KW_F16SAMPLER3_D,        B::EbtSampler, 1, 0, 0, B::EbtFloat16,            D::Esd3D,                          COMBINED},
    {           K::KW_F16SAMPLER_BUFFER,        B::EbtSampler, 1, 0, 0, B::EbtFloat16,        D::EsdBuffer,                          COMBINED},
    {             K::KW_F16SAMPLER_CUBE,        B::EbtSampler, 1, 0, 0, B::EbtFloat16,          D::EsdCube,                          COMBINED},
    {       K::KW_F16SAMPLER_CUBE_ARRAY,        B::EbtSampler, 1, 0, 0, B::EbtFloat16,          D::EsdCube,                COMBINED | ARRAYED},
    {K::KW_F16SAMPLER_CUBE_ARRAY_SHADOW,        B::EbtSampler, 1, 0, 0, B::EbtFloat16,          D::EsdCube,       COMBINED | ARRAYED | SHADOW},
    {      K::KW_F16SAMPLER_CUBE_SHADOW,        B::EbtSampler, 1, 0, 0, B::EbtFloat16,          D::EsdCube,                 COMBINED | SHADOW},
    {            K::KW_F16SUBPASS_INPUT,        B::EbtSampler, 1, 0, 0, B::EbtFloat16,       D::EsdSubpass,                             IMAGE},
    {         K::KW_F16SUBPASS_INPUT_MS,        B::EbtSampler, 1, 0, 0, B::EbtFloat16,       D::EsdSubpass,              IMAGE | MULTISAMPLED},
    {               K::KW_F16TEXTURE1_D,        B::EbtSampler, 1, 0, 0, B::EbtFloat16,            D::Esd1D,                                 0},
    {         K::KW_F16TEXTURE1_D_ARRAY,        B::EbtSampler, 1, 0, 0, B::EbtFloat16,            D::Esd1D,                           ARRAYED},
    {               K::KW_F16TEXTURE2_D,        B::EbtSampler, 1, 0, 0, B::EbtFloat16,            D::Esd2D,                                 0},
    {             K::KW_F16TEXTURE2_DMS,        B::EbtSampler, 1, 0, 0, B::EbtFloat16,            D::Esd2D,                      MULTISAMPLED},
    {       K::KW_F16TEXTURE2_DMS_ARRAY,        B::EbtSampler, 1, 0, 0, B::EbtFloat16,            D::Esd2D,            ARRAYED | MULTISAMPLED},
    {         K::KW_F16TEXTURE2_D_ARRAY,        B::EbtSampler, 1, 0, 0, B::EbtFloat16,            D::Esd2D,                           ARRAYED},
    {          K::KW_F16TEXTURE2_D_RECT,        B::EbtSampler, 1, 0, 0, B::EbtFloat16,          D::EsdRect,                                 0},
    {               K::KW_F16TEXTURE3_D,        B::EbtSampler, 1, 0, 0, B::EbtFloat16,            D::Esd3D,                                 0},
    {           K::KW_F16TEXTURE_BUFFER,        B::EbtSampler, 1, 0, 0, B::EbtFloat16,        D::EsdBuffer,                                 0},
    {             K::KW_F16TEXTURE_CUBE,        B::EbtSampler, 1, 0, 0, B::EbtFloat16,          D::EsdCube,                                 0},
    {       K::KW_F16TEXTURE_CUBE_ARRAY,        B::EbtSampler, 1, 0, 0, B::EbtFloat16,          D::EsdCube,                           ARRAYED},
    {                     K::KW_F16VEC2,        B::EbtFloat16, 2, 0, 0,    B::EbtVoid,          D::EsdNone,                                 0},
    {                     K::KW_F16VEC3,        B::EbtFloat16, 3, 0, 0,    B::EbtVoid,          D::EsdNone,                                 0},
    {                     K::KW_F16VEC4,        B::EbtFloat16, 4, 0, 0,    B::EbtVoid,          D::EsdNone,                                 0},
    {                     K::KW_F32MAT2,          B::EbtFloat, 1, 2, 2,    B::EbtVoid,          D::EsdNone,                                 0},
    {                   K::KW_F32MAT2X2,          B::EbtFloat, 1, 2, 2,    B::EbtVoid,          D::EsdNone,                                 0},
    {                   K::KW_F32MAT2X3,          B::EbtFloat, 1, 2, 3,    B::EbtVoid,          D::EsdNone,                                 0},
    {                   K::KW_F32MAT2X4,          B::EbtFloat, 1, 2, 4,    B::EbtVoid,          D::EsdNone,                                 0},
    {                     K::KW_F32MAT3,          B::EbtFloat, 1, 3, 3,    B::EbtVoid,          D::EsdNone,                                 0},
    {                   K::KW_F32MAT3X2,          B::EbtFloat, 1, 3, 2,    B::EbtVoid,          D::EsdNone,                                 0},
    {                   K::KW_F32MAT3X3,          B::EbtFloat, 1, 3, 3,    B::EbtVoid,          D::EsdNone,                                 0},
    {                   K::KW_F32MAT3X4,          B::EbtFloat, 1, 3, 4,    B::EbtVoid,          D::EsdNone,                                 0},
    {                     K::KW_F32MAT4,          B::EbtFloat, 1, 4, 4,    B::EbtVoid,          D::EsdNone,                                 0},
    {                   K::KW_F32MAT4X2,          B::EbtFloat, 1, 4, 2,    B::EbtVoid,          D::EsdNone,                                 0},
    {                   K::KW_F32MAT4X3,          B::EbtFloat, 1, 4, 3,    B::EbtVoid,          D::EsdNone,                                 0},
    {                   K::KW_F32MAT4X4,          B::EbtFloat, 1, 4, 4,    B::EbtVoid,          D::EsdNone,                                 0},
    {                     K::KW_F32VEC2,          B::EbtFloat, 2, 0, 0,    B::EbtVoid,          D::EsdNone,                                 0},
    {                     K::KW_F32VEC3,          B::EbtFloat, 3, 0, 0,    B::EbtVoid,          D::EsdNone,                                 0},
    {                     K::KW_F32VEC4,          B::EbtFloat, 4, 0, 0,    B::EbtVoid,          D::EsdNone,                                 0},
    {                     K::KW_F64MAT2,         B::EbtDouble, 1, 2, 2,    B::EbtVoid,          D::EsdNone,                                 0},
    {                   K::KW_F64MAT2X2,         B::EbtDouble, 1, 2, 2,    B::EbtVoid,          D::EsdNone,                                 0},
    {                   K::KW_F64MAT2X3,         B::EbtDouble, 1, 2, 3,    B::EbtVoid,          D::EsdNone,                                 0},
    {                   K::KW_F64MAT2X4,         B::EbtDouble, 1, 2, 4,    B::EbtVoid,          D::EsdNone,                                 0},
    {                     K::KW_F64MAT3,         B::EbtDouble, 1, 3, 3,    B::EbtVoid,          D::EsdNone,                                 0},
    {                   K::KW_F64MAT3X2,         B::EbtDouble, 1, 3, 2,    B::EbtVoid,          D::EsdNone,                                 0},
    {                   K::KW_F64MAT3X3,         B::EbtDouble, 1, 3, 3,    B::EbtVoid,          D::EsdNone,                                 0},
    {                   K::KW_F64MAT3X4,         B::EbtDouble, 1, 3, 4,    B::EbtVoid,          D::EsdNone,                                 0},
    {                     K::KW_F64MAT4,         B::EbtDouble, 1, 4, 4,    B::EbtVoid,          D::EsdNone,                                 0},
    {                   K::KW_F64MAT4X2,         B::EbtDouble, 1, 4, 2,    B::EbtVoid,          D::EsdNone,                                 0},
    {                   K::KW_F64MAT4X3,         B::EbtDouble, 1, 4, 3,    B::EbtVoid,          D::EsdNone,                                 0},
    {                   K::KW_F64MAT4X4,         B::EbtDouble, 1, 4, 4,    B::EbtVoid,          D::EsdNone,                                 0},
    {                     K::KW_F64VEC2,         B::EbtDouble, 2, 0, 0,    B::EbtVoid,          D::EsdNone,                                 0},
    {                     K::KW_F64VEC3,         B::EbtDouble, 3, 0, 0,    B::EbtVoid,          D::EsdNone,                                 0},
    {                     K::KW_F64VEC4,         B::EbtDouble, 4, 0, 0,    B::EbtVoid,          D::EsdNone,                                 0},
    {                 K::KW_FCOOPMAT_NV,          B::EbtFloat, 1, 0, 0,    B::EbtVoid,          D::EsdNone,                        COOPMAT_NV},
    {                   K::KW_FE4M3VEC2,      B::EbtFloatE4M3, 2, 0, 0,    B::EbtVoid,          D::EsdNone,                                 0},
    {                   K::KW_FE4M3VEC3,      B::EbtFloatE4M3, 3, 0, 0,    B::EbtVoid,          D::EsdNone,                                 0},
    {                   K::KW_FE4M3VEC4,      B::EbtFloatE4M3, 4, 0, 0,    B::EbtVoid,          D::EsdNone,                                 0},
    {                   K::KW_FE5M2VEC2,      B::EbtFloatE5M2, 2, 0, 0,    B::EbtVoid,          D::EsdNone,                                 0},
    {                   K::KW_FE5M2VEC3,      B::EbtFloatE5M2, 3, 0, 0,    B::EbtVoid,          D::EsdNone,                                 0},
    {                   K::KW_FE5M2VEC4,      B::EbtFloatE5M2, 4, 0, 0,    B::EbtVoid,          D::EsdNone,                                 0},
    {                       K::KW_FLOAT,          B::EbtFloat, 1, 0, 0,    B::EbtVoid,          D::EsdNone,                                 0},
    {                   K::KW_FLOAT16_T,        B::EbtFloat16, 1, 0, 0,    B::EbtVoid,          D::EsdNone,                                 0},
    {                   K::KW_FLOAT32_T,          B::EbtFloat, 1, 0, 0,    B::EbtVoid,          D::EsdNone,                                 0},
    {                   K::KW_FLOAT64_T,         B::EbtDouble, 1, 0, 0,    B::EbtVoid,          D::EsdNone,                                 0},
    {                 K::KW_FLOATE4M3_T,      B::EbtFloatE4M3, 1, 0, 0,    B::EbtVoid,          D::EsdNone,                                 0},
    {                 K::KW_FLOATE5M2_T,      B::EbtFloatE5M2, 1, 0, 0,    B::EbtVoid,          D::EsdNone,                                 0},
    {                    K::KW_FUNCTION,       B::EbtFunction, 1, 0, 0,    B::EbtVoid,          D::EsdNone,                                 0},
    {               K::KW_HIT_OBJECT_NV,    B::EbtHitObjectNV, 1, 0, 0,    B::EbtVoid,          D::EsdNone,                                 0},
    {                     K::KW_I16VEC2,          B::EbtInt16, 2, 0, 0,    B::EbtVoid,          D::EsdNone,                                 0},
    {                     K::KW_I16VEC3,          B::EbtInt16, 3, 0, 0,    B::EbtVoid,          D::EsdNone,                                 0},
    {                     K::KW_I16VEC4,          B::EbtInt16, 4, 0, 0,    B::EbtVoid,          D::EsdNone,                                 0},
    {                     K::KW_I32VEC2,            B::EbtInt, 2, 0, 0,    B::EbtVoid,          D::EsdNone,                                 0},
    {                     K::KW_I32VEC3,            B::EbtInt, 3, 0, 0,    B::EbtVoid,          D::EsdNone,                                 0},
    {                     K::KW_I32VEC4,            B::EbtInt, 4, 0, 0,    B::EbtVoid,          D::EsdNone,                                 0},
    {                 K::KW_I64IMAGE1_D,        B::EbtSampler, 1, 0, 0,   B::EbtInt64,            D::Esd1D,                             IMAGE},
    {           K::KW_I64IMAGE1_D_ARRAY,        B::EbtSampler, 1, 0, 0,   B::EbtInt64,            D::Esd1D,                   IMAGE | ARRAYED},
    {                 K::KW_I64IMAGE2_D,        B::EbtSampler, 1, 0, 0,   B::EbtInt64,            D::Esd2D,                             IMAGE},
    {               K::KW_I64IMAGE2_DMS,        B::EbtSampler, 1, 0, 0,   B::EbtInt64,            D::Esd2D,              IMAGE | MULTISAMPLED},
    {         K::KW_I64IMAGE2_DMS_ARRAY,        B::EbtSampler, 1, 0, 0,   B::EbtInt64,            D::Esd2D,    IMAGE | ARRAYED | MULTISAMPLED},
    {           K::KW_I64IMAGE2_D_ARRAY,        B::EbtSampler, 1, 0, 0,   B::EbtInt64,            D::Esd2D,                   IMAGE | ARRAYED},
    {            K::KW_I64IMAGE2_D_RECT,        B::EbtSampler, 1, 0, 0,   B::EbtInt64,          D::EsdRect,                             IMAGE},
    {                 K::KW_I64IMAGE3_D,        B::EbtSampler, 1, 0, 0,   B::EbtInt64,            D::Esd3D,                             IMAGE},
    {             K::KW_I64IMAGE_BUFFER,        B::EbtSampler, 1, 0, 0,   B::EbtInt64,        D::EsdBuffer,                             IMAGE},
    {               K::KW_I64IMAGE_CUBE,        B::EbtSampler, 1, 0, 0,   B::EbtInt64,          D::EsdCube,                             IMAGE},
    {         K::KW_I64IMAGE_CUBE_ARRAY,        B::EbtSampler, 1, 0, 0,   B::EbtInt64,          D::EsdCube,                   IMAGE | ARRAYED},
    {                     K::KW_I64VEC2,          B::EbtInt64, 2, 0, 0,    B::EbtVoid,          D::EsdNone,                                 0},
    {                     K::KW_I64VEC3,          B::EbtInt64, 3, 0, 0,    B::EbtVoid,          D::EsdNone,                                 0},
    {                     K::KW_I64VEC4,          B::EbtInt64, 4, 0, 0,    B::EbtVoid,          D::EsdNone,                                 0},
    {                      K::KW_I8VEC2,           B::EbtInt8, 2, 0, 0,    B::EbtVoid,          D::EsdNone,                                 0},
    {                      K::KW_I8VEC3,           B::EbtInt8, 3, 0, 0,    B::EbtVoid,          D::EsdNone,                                 0},
    {                      K::KW_I8VEC4,           B::EbtInt8, 4, 0, 0,    B::EbtVoid,          D::EsdNone,                                 0},
    {             K::KW_IATTACHMENT_EXT,        B::EbtSampler, 1, 0, 0,     B::EbtInt, D::EsdAttachmentEXT,                             IMAGE},
    {                 K::KW_ICOOPMAT_NV,            B::EbtInt, 1, 0, 0,    B::EbtVoid,          D::EsdNone,                        COOPMAT_NV},
    {                  K::KW_IIMAGE_1_D,        B::EbtSampler, 1, 0, 0,     B::EbtInt,            D::Esd1D,                             IMAGE},
    {            K::KW_IIMAGE_1_D_ARRAY,        B::EbtSampler, 1, 0, 0,     B::EbtInt,            D::Esd1D,                   IMAGE | ARRAYED},
    {                  K::KW_IIMAGE_2_D,        B::EbtSampler, 1, 0, 0,     B::EbtInt,            D::Esd2D,                             IMAGE},
    {                K::KW_IIMAGE_2_DMS,        B::EbtSampler, 1, 0, 0,     B::EbtInt,            D::Esd2D,              IMAGE | MULTISAMPLED},
    {          K::KW_IIMAGE_2_DMS_ARRAY,        B::EbtSampler, 1, 0, 0,     B::EbtInt,            D::Esd2D,    IMAGE | ARRAYED | MULTISAMPLED},
    {            K::KW_IIMAGE_2_D_ARRAY,        B::EbtSampler, 1, 0, 0,     B::EbtInt,            D::Esd2D,                   IMAGE | ARRAYED},
    {             K::KW_IIMAGE_2_D_RECT,        B::EbtSampler, 1, 0, 0,     B::EbtInt,          D::EsdRect,                             IMAGE},
    {                  K::KW_IIMAGE_3_D,        B::EbtSampler, 1, 0, 0,     B::EbtInt,            D::Esd3D,                             IMAGE},
    {               K::KW_IIMAGE_BUFFER,        B::EbtSampler, 1, 0, 0,     B::EbtInt,        D::EsdBuffer,                             IMAGE},
    {                 K::KW_IIMAGE_CUBE,        B::EbtSampler, 1, 0, 0,     B::EbtInt,          D::EsdCube,                             IMAGE},
    {           K::KW_IIMAGE_CUBE_ARRAY,        B::EbtSampler, 1, 0, 0,     B::EbtInt,          D::EsdCube,                   IMAGE | ARRAYED},
    {                   K::KW_IMAGE_1_D,        B::EbtSampler, 1, 0, 0,   B::EbtFloat,            D::Esd1D,                             IMAGE},
    {             K::KW_IMAGE_1_D_ARRAY,        B::EbtSampler, 1, 0, 0,   B::EbtFloat,            D::Esd1D,                   IMAGE | ARRAYED},
    {                   K::KW_IMAGE_2_D,        B::EbtSampler, 1, 0, 0,   B::EbtFloat,            D::Esd2D,                             IMAGE},
    {                 K::KW_IMAGE_2_DMS,        B::EbtSampler, 1, 0, 0,   B::EbtFloat,            D::Esd2D,              IMAGE | MULTISAMPLED},
    {           K::KW_IMAGE_2_DMS_ARRAY,        B::EbtSampler, 1, 0, 0,   B::EbtFloat,            D::Esd2D,    IMAGE | ARRAYED | MULTISAMPLED},
    {             K::KW_IMAGE_2_D_ARRAY,        B::EbtSampler, 1, 0, 0,   B::EbtFloat,            D::Esd2D,                   IMAGE | ARRAYED},
    {              K::KW_IMAGE_2_D_RECT,        B::EbtSampler, 1, 0, 0,   B::EbtFloat,          D::EsdRect,                             IMAGE},
    {                   K::KW_IMAGE_3_D,        B::EbtSampler, 1, 0, 0,   B::EbtFloat,            D::Esd3D,                             IMAGE},
    {                K::KW_IMAGE_BUFFER,        B::EbtSampler, 1, 0, 0,   B::EbtFloat,        D::EsdBuffer,                             IMAGE},
    {                  K::KW_IMAGE_CUBE,        B::EbtSampler, 1, 0, 0,   B::EbtFloat,          D::EsdCube,                             IMAGE},
    {            K::KW_IMAGE_CUBE_ARRAY,        B::EbtSampler, 1, 0, 0,   B::EbtFloat,          D::EsdCube,                   IMAGE | ARRAYED},
    {                         K::KW_INT,            B::EbtInt, 1, 0, 0,    B::EbtVoid,          D::EsdNone,                                 0},
    {                     K::KW_INT16_T,          B::EbtInt16, 1, 0, 0,    B::EbtVoid,          D::EsdNone,                                 0},
    {                     K::KW_INT32_T,            B::EbtInt, 1, 0, 0,    B::EbtVoid,          D::EsdNone,                                 0},
    {                     K::KW_INT64_T,          B::EbtInt64, 1, 0, 0,    B::EbtVoid,          D::EsdNone,                                 0},
    {                      K::KW_INT8_T,           B::EbtInt8, 1, 0, 0,    B::EbtVoid,          D::EsdNone,                                 0},
    {                K::KW_ISAMPLER_1_D,        B::EbtSampler, 1, 0, 0,     B::EbtInt,            D::Esd1D,                          COMBINED},
    {          K::KW_ISAMPLER_1_D_ARRAY,        B::EbtSampler, 1, 0, 0,     B::EbtInt,            D::Esd1D,                COMBINED | ARRAYED},
    {                K::KW_ISAMPLER_2_D,        B::EbtSampler, 1, 0, 0,     B::EbtInt,            D::Esd2D,                          COMBINED},
    {              K::KW_ISAMPLER_2_DMS,        B::EbtSampler, 1, 0, 0,     B::EbtInt,            D::Esd2D,           COMBINED | MULTISAMPLED},
    {        K::KW_ISAMPLER_2_DMS_ARRAY,        B::EbtSampler, 1, 0, 0,     B::EbtInt,            D::Esd2D, COMBINED | ARRAYED | MULTISAMPLED},
    {          K::KW_ISAMPLER_2_D_ARRAY,        B::EbtSampler, 1, 0, 0,     B::EbtInt,            D::Esd2D,                COMBINED | ARRAYED},
    {           K::KW_ISAMPLER_2_D_RECT,        B::EbtSampler, 1, 0, 0,     B::EbtInt,          D::EsdRect,                          COMBINED},
    {                K::KW_ISAMPLER_3_D,        B::EbtSampler, 1, 0, 0,     B::EbtInt,            D::Esd3D,                          COMBINED},
    {             K::KW_ISAMPLER_BUFFER,        B::EbtSampler, 1, 0, 0,     B::EbtInt,        D::EsdBuffer,                          COMBINED},
    {               K::KW_ISAMPLER_CUBE,        B::EbtSampler, 1, 0, 0,     B::EbtInt,          D::EsdCube,                          COMBINED},
    {         K::KW_ISAMPLER_CUBE_ARRAY,        B::EbtSampler, 1, 0, 0,     B::EbtInt,          D::EsdCube,                COMBINED | ARRAYED},
    {              K::KW_ISUBPASS_INPUT,        B::EbtSampler, 1, 0, 0,     B::EbtInt,       D::EsdSubpass,                             IMAGE},
    {           K::KW_ISUBPASS_INPUT_MS,        B::EbtSampler, 1, 0, 0,     B::EbtInt,       D::EsdSubpass,              IMAGE | MULTISAMPLED},
    {                 K::KW_ITEXTURE1_D,        B::EbtSampler, 1, 0, 0,     B::EbtInt,            D::Esd1D,                                 0},
    {           K::KW_ITEXTURE1_D_ARRAY,        B::EbtSampler, 1, 0, 0,     B::EbtInt,            D::Esd1D,                           ARRAYED},
    {                 K::KW_ITEXTURE2_D,        B::EbtSampler, 1, 0, 0,     B::EbtInt,            D::Esd2D,                                 0},
    {               K::KW_ITEXTURE2_DMS,        B::EbtSampler, 1, 0, 0,     B::EbtInt,            D::Esd2D,                      MULTISAMPLED},
    {         K::KW_ITEXTURE2_DMS_ARRAY,        B::EbtSampler, 1, 0, 0,     B::EbtInt,            D::Esd2D,            ARRAYED | MULTISAMPLED},
    {           K::KW_ITEXTURE2_D_ARRAY,        B::EbtSampler, 1, 0, 0,     B::EbtInt,            D::Esd2D,                           ARRAYED},
    {            K::KW_ITEXTURE2_D_RECT,        B::EbtSampler, 1, 0, 0,     B::EbtInt,          D::EsdRect,                                 0},
    {                 K::KW_ITEXTURE3_D,        B::EbtSampler, 1, 0, 0,     B::EbtInt,            D::Esd3D,                                 0},
    {             K::KW_ITEXTURE_BUFFER,        B::EbtSampler, 1, 0, 0,     B::EbtInt,        D::EsdBuffer,                                 0},
    {               K::KW_ITEXTURE_CUBE,        B::EbtSampler, 1, 0, 0,     B::EbtInt,          D::EsdCube,                                 0},
    {         K::KW_ITEXTURE_CUBE_ARRAY,        B::EbtSampler, 1, 0, 0,     B::EbtInt,          D::EsdCube,                           ARRAYED},
    {                      K::KW_IVEC_2,            B::EbtInt, 2, 0, 0,    B::EbtVoid,          D::EsdNone,                                 0},
    {                      K::KW_IVEC_3,            B::EbtInt, 3, 0, 0,    B::EbtVoid,          D::EsdNone,                                 0},
    {                      K::KW_IVEC_4,            B::EbtInt, 4, 0, 0,    B::EbtVoid,          D::EsdNone,                                 0},
    {                       K::KW_MAT_2,          B::EbtFloat, 1, 2, 2,    B::EbtVoid,          D::EsdNone,                                 0},
    {                    K::KW_MAT_2X_2,          B::EbtFloat, 1, 2, 2,    B::EbtVoid,          D::EsdNone,                                 0},
    {                    K::KW_MAT_2X_3,          B::EbtFloat, 1, 2, 3,    B::EbtVoid,          D::EsdNone,                                 0},
    {                    K::KW_MAT_2X_4,          B::EbtFloat, 1, 2, 4,    B::EbtVoid,          D::EsdNone,                                 0},
    {                       K::KW_MAT_3,          B::EbtFloat, 1, 3, 3,    B::EbtVoid,          D::EsdNone,                                 0},
    {                    K::KW_MAT_3X_2,          B::EbtFloat, 1, 3, 2,    B::EbtVoid,          D::EsdNone,                                 0},
    {                    K::KW_MAT_3X_3,          B::EbtFloat, 1, 3, 3,    B::EbtVoid,          D::EsdNone,                                 0},
    {                    K::KW_MAT_3X_4,          B::EbtFloat, 1, 3, 4,    B::EbtVoid,          D::EsdNone,                                 0},
    {                       K::KW_MAT_4,          B::EbtFloat, 1, 4, 4,    B::EbtVoid,          D::EsdNone,                                 0},
    {                    K::KW_MAT_4X_2,          B::EbtFloat, 1, 4, 2,    B::EbtVoid,          D::EsdNone,                                 0},
    {                    K::KW_MAT_4X_3,          B::EbtFloat, 1, 4, 3,    B::EbtVoid,          D::EsdNone,                                 0},
    {                    K::KW_MAT_4X_4,          B::EbtFloat, 1, 4, 4,    B::EbtVoid,          D::EsdNone,                                 0},
    {               K::KW_RAY_QUERY_EXT,       B::EbtRayQuery, 1, 0, 0,    B::EbtVoid,          D::EsdNone,                                 0},
    {                     K::KW_SAMPLER,        B::EbtSampler, 1, 0, 0,    B::EbtVoid,          D::EsdNone,                              PURE},
    {                 K::KW_SAMPLER_1_D,        B::EbtSampler, 1, 0, 0,   B::EbtFloat,            D::Esd1D,                          COMBINED},
    {           K::KW_SAMPLER_1_D_ARRAY,        B::EbtSampler, 1, 0, 0,   B::EbtFloat,            D::Esd1D,                COMBINED | ARRAYED},
    {    K::KW_SAMPLER_1_D_ARRAY_SHADOW,        B::EbtSampler, 1, 0, 0,   B::EbtFloat,            D::Esd1D,       COMBINED | ARRAYED | SHADOW},
    {          K::KW_SAMPLER_1_D_SHADOW,        B::EbtSampler, 1, 0, 0,   B::EbtFloat,            D::Esd1D,                 COMBINED | SHADOW},
    {                 K::KW_SAMPLER_2_D,        B::EbtSampler, 1, 0, 0,   B::EbtFloat,            D::Esd2D,                          COMBINED},
    {               K::KW_SAMPLER_2_DMS,        B::EbtSampler, 1, 0, 0,   B::EbtFloat,            D::Esd2D,           COMBINED | MULTISAMPLED},
    {         K::KW_SAMPLER_2_DMS_ARRAY,        B::EbtSampler, 1, 0, 0,   B::EbtFloat,            D::Esd2D, COMBINED | ARRAYED | MULTISAMPLED},
    {           K::KW_SAMPLER_2_D_ARRAY,        B::EbtSampler, 1, 0, 0,   B::EbtFloat,            D::Esd2D,                COMBINED | ARRAYED},
    {    K::KW_SAMPLER_2_D_ARRAY_SHADOW,        B::EbtSampler, 1, 0, 0,   B::EbtFloat,            D::Esd2D,       COMBINED | ARRAYED | SHADOW},
    {            K::KW_SAMPLER_2_D_RECT,        B::EbtSampler, 1, 0, 0,   B::EbtFloat,          D::EsdRect,                          COMBINED},
    {     K::KW_SAMPLER_2_D_RECT_SHADOW,        B::EbtSampler, 1, 0, 0,   B::EbtFloat,          D::EsdRect,                 COMBINED | SHADOW},
    {          K::KW_SAMPLER_2_D_SHADOW,        B::EbtSampler, 1, 0, 0,   B::EbtFloat,            D::Esd2D,                 COMBINED | SHADOW},
    {                 K::KW_SAMPLER_3_D,        B::EbtSampler, 1, 0, 0,   B::EbtFloat,            D::Esd3D,                          COMBINED},
    {              K::KW_SAMPLER_BUFFER,        B::EbtSampler, 1, 0, 0,   B::EbtFloat,        D::EsdBuffer,                          COMBINED},
    {                K::KW_SAMPLER_CUBE,        B::EbtSampler, 1, 0, 0,   B::EbtFloat,          D::EsdCube,                          COMBINED},
    {          K::KW_SAMPLER_CUBE_ARRAY,        B::EbtSampler, 1, 0, 0,   B::EbtFloat,          D::EsdCube,                COMBINED | ARRAYED},
    {   K::KW_SAMPLER_CUBE_ARRAY_SHADOW,        B::EbtSampler, 1, 0, 0,   B::EbtFloat,          D::EsdCube,       COMBINED | ARRAYED | SHADOW},
    {         K::KW_SAMPLER_CUBE_SHADOW,        B::EbtSampler, 1, 0, 0,   B::EbtFloat,          D::EsdCube,                 COMBINED | SHADOW},
    {  K::KW_SAMPLER_EXTERNAL2_DY2_YEXT,        B::EbtSampler, 1, 0, 0,   B::EbtFloat,            D::Esd2D,                    COMBINED | YUV},
    {        K::KW_SAMPLER_EXTERNAL_OES,        B::EbtSampler, 1, 0, 0,   B::EbtFloat,            D::Esd2D,               COMBINED | EXTERNAL},
    {              K::KW_SAMPLER_SHADOW,        B::EbtSampler, 1, 0, 0,    B::EbtVoid,          D::EsdNone,                     PURE | SHADOW},
    {               K::KW_SUBPASS_INPUT,        B::EbtSampler, 1, 0, 0,   B::EbtFloat,       D::EsdSubpass,                             IMAGE},
    {            K::KW_SUBPASS_INPUT_MS,        B::EbtSampler, 1, 0, 0,   B::EbtFloat,       D::EsdSubpass,              IMAGE | MULTISAMPLED},
    {                  K::KW_TENSOR_ARM,      B::EbtTensorARM, 1, 0, 0,    B::EbtVoid,          D::EsdNone,                        TENSOR_ARM},
    {            K::KW_TENSOR_LAYOUT_NV, B::EbtTensorLayoutNV, 1, 0, 0,    B::EbtVoid,          D::EsdNone,                                 0},
    {              K::KW_TENSOR_VIEW_NV,   B::EbtTensorViewNV, 1, 0, 0,    B::EbtVoid,          D::EsdNone,                                 0},
    {                  K::KW_TEXTURE1_D,        B::EbtSampler, 1, 0, 0,   B::EbtFloat,            D::Esd1D,                                 0},
    {            K::KW_TEXTURE1_D_ARRAY,        B::EbtSampler, 1, 0, 0,   B::EbtFloat,            D::Esd1D,                           ARRAYED},
    {                  K::KW_TEXTURE2_D,        B::EbtSampler, 1, 0, 0,   B::EbtFloat,            D::Esd2D,                                 0},
    {                K::KW_TEXTURE2_DMS,        B::EbtSampler, 1, 0, 0,   B::EbtFloat,            D::Esd2D,                      MULTISAMPLED},
    {          K::KW_TEXTURE2_DMS_ARRAY,        B::EbtSampler, 1, 0, 0,   B::EbtFloat,            D::Esd2D,            ARRAYED | MULTISAMPLED},
    {            K::KW_TEXTURE2_D_ARRAY,        B::EbtSampler, 1, 0, 0,   B::EbtFloat,            D::Esd2D,                           ARRAYED},
    {             K::KW_TEXTURE2_D_RECT,        B::EbtSampler, 1, 0, 0,   B::EbtFloat,          D::EsdRect,                                 0},
    {                  K::KW_TEXTURE3_D,        B::EbtSampler, 1, 0, 0,   B::EbtFloat,            D::Esd3D,                                 0},
    {              K::KW_TEXTURE_BUFFER,        B::EbtSampler, 1, 0, 0,   B::EbtFloat,        D::EsdBuffer,                                 0},
    {                K::KW_TEXTURE_CUBE,        B::EbtSampler, 1, 0, 0,   B::EbtFloat,          D::EsdCube,                                 0},
    {          K::KW_TEXTURE_CUBE_ARRAY,        B::EbtSampler, 1, 0, 0,   B::EbtFloat,          D::EsdCube,                           ARRAYED},
    {                     K::KW_U16VEC2,         B::EbtUint16, 2, 0, 0,    B::EbtVoid,          D::EsdNone,                                 0},
    {                     K::KW_U16VEC3,         B::EbtUint16, 3, 0, 0,    B::EbtVoid,          D::EsdNone,                                 0},
    {                     K::KW_U16VEC4,         B::EbtUint16, 4, 0, 0,    B::EbtVoid,          D::EsdNone,                                 0},
    {                     K::KW_U32VEC2,           B::EbtUint, 2, 0, 0,    B::EbtVoid,          D::EsdNone,                                 0},
    {                     K::KW_U32VEC3,           B::EbtUint, 3, 0, 0,    B::EbtVoid,          D::EsdNone,                                 0},
    {                     K::KW_U32VEC4,           B::EbtUint, 4, 0, 0,    B::EbtVoid,          D::EsdNone,                                 0},
    {                 K::KW_U64IMAGE1_D,        B::EbtSampler, 1, 0, 0,  B::EbtUint64,            D::Esd1D,                             IMAGE},
    {           K::KW_U64IMAGE1_D_ARRAY,        B::EbtSampler, 1, 0, 0,  B::EbtUint64,            D::Esd1D,                   IMAGE | ARRAYED},
    {                 K::KW_U64IMAGE2_D,        B::EbtSampler, 1, 0, 0,  B::EbtUint64,            D::Esd2D,                             IMAGE},
    {               K::KW_U64IMAGE2_DMS,        B::EbtSampler, 1, 0, 0,  B::EbtUint64,            D::Esd2D,              IMAGE | MULTISAMPLED},
    {         K::KW_U64IMAGE2_DMS_ARRAY,        B::EbtSampler, 1, 0, 0,  B::EbtUint64,            D::Esd2D,    IMAGE | ARRAYED | MULTISAMPLED},
    {           K::KW_U64IMAGE2_D_ARRAY,        B::EbtSampler, 1, 0, 0,  B::EbtUint64,            D::Esd2D,                   IMAGE | ARRAYED},
    {            K::KW_U64IMAGE2_D_RECT,        B::EbtSampler, 1, 0, 0,  B::EbtUint64,          D::EsdRect,                             IMAGE},
    {                 K::KW_U64IMAGE3_D,        B::EbtSampler, 1, 0, 0,  B::EbtUint64,            D::Esd3D,                             IMAGE},
    {             K::KW_U64IMAGE_BUFFER,        B::EbtSampler, 1, 0, 0,  B::EbtUint64,        D::EsdBuffer,                             IMAGE},
    {               K::KW_U64IMAGE_CUBE,        B::EbtSampler, 1, 0, 0,  B::EbtUint64,          D::EsdCube,                             IMAGE},
    {         K::KW_U64IMAGE_CUBE_ARRAY,        B::EbtSampler, 1, 0, 0,  B::EbtUint64,          D::EsdCube,                   IMAGE | ARRAYED},
    {                     K::KW_U64VEC2,         B::EbtUint64, 2, 0, 0,    B::EbtVoid,          D::EsdNone,                                 0},
    {                     K::KW_U64VEC3,         B::EbtUint64, 3, 0, 0,    B::EbtVoid,          D::EsdNone,                                 0},
    {                     K::KW_U64VEC4,         B::EbtUint64, 4, 0, 0,    B::EbtVoid,          D::EsdNone,                                 0},
    {                      K::KW_U8VEC2,          B::EbtUint8, 2, 0, 0,    B::EbtVoid,          D::EsdNone,                                 0},
    {                      K::KW_U8VEC3,          B::EbtUint8, 3, 0, 0,    B::EbtVoid,          D::EsdNone,                                 0},
    {                      K::KW_U8VEC4,          B::EbtUint8, 4, 0, 0,    B::EbtVoid,          D::EsdNone,                                 0},
    {             K::KW_UATTACHMENT_EXT,        B::EbtSampler, 1, 0, 0,    B::EbtUint, D::EsdAttachmentEXT,                             IMAGE},
    {                 K::KW_UCOOPMAT_NV,           B::EbtUint, 1, 0, 0,    B::EbtVoid,          D::EsdNone,                        COOPMAT_NV},
    {                  K::KW_UIMAGE_1_D,        B::EbtSampler, 1, 0, 0,    B::EbtUint,            D::Esd1D,                             IMAGE},
    {            K::KW_UIMAGE_1_D_ARRAY,        B::EbtSampler, 1, 0, 0,    B::EbtUint,            D::Esd1D,                   IMAGE | ARRAYED},
    {                  K::KW_UIMAGE_2_D,        B::EbtSampler, 1, 0, 0,    B::EbtUint,            D::Esd2D,                             IMAGE},
    {                K::KW_UIMAGE_2_DMS,        B::EbtSampler, 1, 0, 0,    B::EbtUint,            D::Esd2D,              IMAGE | MULTISAMPLED},
    {          K::KW_UIMAGE_2_DMS_ARRAY,        B::EbtSampler, 1, 0, 0,    B::EbtUint,            D::Esd2D,    IMAGE | ARRAYED | MULTISAMPLED},
    {            K::KW_UIMAGE_2_D_ARRAY,        B::EbtSampler, 1, 0, 0,    B::EbtUint,            D::Esd2D,                   IMAGE | ARRAYED},
    {             K::KW_UIMAGE_2_D_RECT,        B::EbtSampler, 1, 0, 0,    B::EbtUint,          D::EsdRect,                             IMAGE},
    {                  K::KW_UIMAGE_3_D,        B::EbtSampler, 1, 0, 0,    B::EbtUint,            D::Esd3D,                             IMAGE},
    {               K::KW_UIMAGE_BUFFER,        B::EbtSampler, 1, 0, 0,    B::EbtUint,        D::EsdBuffer,                             IMAGE},
    {                 K::KW_UIMAGE_CUBE,        B::EbtSampler, 1, 0, 0,    B::EbtUint,          D::EsdCube,                             IMAGE},
    {           K::KW_UIMAGE_CUBE_ARRAY,        B::EbtSampler, 1, 0, 0,    B::EbtUint,          D::EsdCube,                   IMAGE | ARRAYED},
    {                        K::KW_UINT,           B::EbtUint, 1, 0, 0,    B::EbtVoid,          D::EsdNone,                                 0},
    {                    K::KW_UINT16_T,         B::EbtUint16, 1, 0, 0,    B::EbtVoid,          D::EsdNone,                                 0},
    {                    K::KW_UINT32_T,           B::EbtUint, 1, 0, 0,    B::EbtVoid,          D::EsdNone,                                 0},
    {                    K::KW_UINT64_T,         B::EbtUint64, 1, 0, 0,    B::EbtVoid,          D::EsdNone,                                 0},
    {                     K::KW_UINT8_T,          B::EbtUint8, 1, 0, 0,    B::EbtVoid,          D::EsdNone,                                 0},
    {                K::KW_USAMPLER_1_D,        B::EbtSampler, 1, 0, 0,    B::EbtUint,            D::Esd1D,                          COMBINED},
    {          K::KW_USAMPLER_1_D_ARRAY,        B::EbtSampler, 1, 0, 0,    B::EbtUint,            D::Esd1D,                COMBINED | ARRAYED},
    {                K::KW_USAMPLER_2_D,        B::EbtSampler, 1, 0, 0,    B::EbtUint,            D::Esd2D,                          COMBINED},
    {              K::KW_USAMPLER_2_DMS,        B::EbtSampler, 1, 0, 0,    B::EbtUint,            D::Esd2D,           COMBINED | MULTISAMPLED},
    {        K::KW_USAMPLER_2_DMS_ARRAY,        B::EbtSampler, 1, 0, 0,    B::EbtUint,            D::Esd2D, COMBINED | ARRAYED | MULTISAMPLED},
    {          K::KW_USAMPLER_2_D_ARRAY,        B::EbtSampler, 1, 0, 0,    B::EbtUint,            D::Esd2D,                COMBINED | ARRAYED},
    {           K::KW_USAMPLER_2_D_RECT,        B::EbtSampler, 1, 0, 0,    B::EbtUint,          D::EsdRect,                          COMBINED},
    {                K::KW_USAMPLER_3_D,        B::EbtSampler, 1, 0, 0,    B::EbtUint,            D::Esd3D,                          COMBINED},
    {             K::KW_USAMPLER_BUFFER,        B::EbtSampler, 1, 0, 0,    B::EbtUint,        D::EsdBuffer,                          COMBINED},
    {               K::KW_USAMPLER_CUBE,        B::EbtSampler, 1, 0, 0,    B::EbtUint,          D::EsdCube,                          COMBINED},
    {         K::KW_USAMPLER_CUBE_ARRAY,        B::EbtSampler, 1, 0, 0,    B::EbtUint,          D::EsdCube,                COMBINED | ARRAYED},
    {              K::KW_USUBPASS_INPUT,        B::EbtSampler, 1, 0, 0,    B::EbtUint,       D::EsdSubpass,                             IMAGE},
    {           K::KW_USUBPASS_INPUT_MS,        B::EbtSampler, 1, 0, 0,    B::EbtUint,       D::EsdSubpass,              IMAGE | MULTISAMPLED},
    {                 K::KW_UTEXTURE1_D,        B::EbtSampler, 1, 0, 0,    B::EbtUint,            D::Esd1D,                                 0},
    {           K::KW_UTEXTURE1_D_ARRAY,        B::EbtSampler, 1, 0, 0,    B::EbtUint,            D::Esd1D,                           ARRAYED},
    {                 K::KW_UTEXTURE2_D,        B::EbtSampler, 1, 0, 0,    B::EbtUint,            D::Esd2D,                                 0},
    {               K::KW_UTEXTURE2_DMS,        B::EbtSampler, 1, 0, 0,    B::EbtUint,            D::Esd2D,                      MULTISAMPLED},
    {         K::KW_UTEXTURE2_DMS_ARRAY,        B::EbtSampler, 1, 0, 0,    B::EbtUint,            D::Esd2D,            ARRAYED | MULTISAMPLED},
    {           K::KW_UTEXTURE2_D_ARRAY,        B::EbtSampler, 1, 0, 0,    B::EbtUint,            D::Esd2D,                           ARRAYED},
    {            K::KW_UTEXTURE2_D_RECT,        B::EbtSampler, 1, 0, 0,    B::EbtUint,          D::EsdRect,                                 0},
    {                 K::KW_UTEXTURE3_D,        B::EbtSampler, 1, 0, 0,    B::EbtUint,            D::Esd3D,                                 0},
    {             K::KW_UTEXTURE_BUFFER,        B::EbtSampler, 1, 0, 0,    B::EbtUint,        D::EsdBuffer,                                 0},
    {               K::KW_UTEXTURE_CUBE,        B::EbtSampler, 1, 0, 0,    B::EbtUint,          D::EsdCube,                                 0},
    {         K::KW_UTEXTURE_CUBE_ARRAY,        B::EbtSampler, 1, 0, 0,    B::EbtUint,          D::EsdCube,                           ARRAYED},
    {                      K::KW_UVEC_2,           B::EbtUint, 2, 0, 0,    B::EbtVoid,          D::EsdNone,                                 0},
    {                      K::KW_UVEC_3,           B::EbtUint, 3, 0, 0,    B::EbtVoid,          D::EsdNone,                                 0},
    {                      K::KW_UVEC_4,           B::EbtUint, 4, 0, 0,    B::EbtVoid,          D::EsdNone,                                 0},
    {                       K::KW_VEC_2,          B::EbtFloat, 2, 0, 0,    B::EbtVoid,          D::EsdNone,                                 0},
    {                       K::KW_VEC_3,          B::EbtFloat, 3, 0, 0,    B::EbtVoid,          D::EsdNone,                                 0},
    {                       K::KW_VEC_4,          B::EbtFloat, 4, 0, 0,    B::EbtVoid,          D::EsdNone,                                 0},
    {                        K::KW_VOID,           B::EbtVoid, 1, 0, 0,    B::EbtVoid,          D::EsdNone,                                 0},
    // END GENERATED TYPES
    // clang-format on
};

/**
 * @brief Builds a constant direct-index table with no startup or lookup allocation.
 * @return Table covering every lexer token kind.
 */
constexpr auto BuildTypes() {
    std::array<BuiltinTypeRule, static_cast<std::size_t>(K::ERROR_SOURCE_TOO_LARGE) + 1> types{};
    for (const auto& rule : kDeclaredTypes) {
        types[static_cast<std::size_t>(rule.keyword_)] = rule;
    }

    return types;
}

constexpr auto kBuiltinTypes = BuildTypes();

}

/**
 * @brief Converts a lexer token into the matching built-in source type.
 * @param kind Candidate lexical kind.
 * @param type Optional output type. Existing qualifiers are preserved.
 * @return Whether the token is a built-in type name.
 */
bool ParserState::BuiltinType(K kind, IrType* type) noexcept {
    const auto index = static_cast<std::size_t>(kind);
    if (index >= kBuiltinTypes.size() || kBuiltinTypes[index].basic_ == B::EbtNumTypes) {
        return false;
    }

    if (type != nullptr) {
        const auto& rule   = kBuiltinTypes[index];
        type->basic_type_  = rule.basic_;
        type->vector_size_ = rule.cols_ == 0 ? rule.vector_ : 0;
        type->matrix_cols_ = rule.cols_;
        type->matrix_rows_ = rule.rows_;
        if (rule.basic_ == B::EbtSampler) {
            auto& sampler     = type->sampler_;
            sampler.type_     = rule.sampler_;
            sampler.dim_      = rule.dim_;
            sampler.arrayed_  = (rule.flags_ & ARRAYED) != 0;
            sampler.shadow_   = (rule.flags_ & SHADOW) != 0;
            sampler.ms_       = (rule.flags_ & MULTISAMPLED) != 0;
            sampler.image_    = (rule.flags_ & IMAGE) != 0;
            sampler.combined_ = (rule.flags_ & COMBINED) != 0;
            sampler.sampler_  = (rule.flags_ & PURE) != 0;
            sampler.external_ = (rule.flags_ & EXTERNAL) != 0;
            sampler.yuv_      = (rule.flags_ & YUV) != 0;
        } else {
            type->coopmat_nv_      = (rule.flags_ & COOPMAT_NV) != 0;
            type->coopmat_khr_     = (rule.flags_ & COOPMAT_KHR) != 0;
            type->coopvec_nv_      = (rule.flags_ & COOPVEC_NV) != 0;
            type->tensor_rank_arm_ = (rule.flags_ & TENSOR_ARM) != 0;
        }
    }

    return true;
}

}
