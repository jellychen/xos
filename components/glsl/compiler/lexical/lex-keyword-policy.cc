/**
 * @file lex-keyword-policy.cc
 * @brief Standalone keyword/version/extension decisions imported by benchmark/lex-import-policy.py.
 * @details Adapted from the pinned glslang keyword definitions; see
 * benchmark/lexical/keyword-policy-notice.txt.
 */

#include "lex-keyword-policy.h"

namespace GLSL {
namespace {

/**
 * @brief Applies the desktop-keyword/ES-300-reservation transition.
 * @param kind Candidate keyword.
 * @param options Effective family and version.
 * @param version First desktop keyword version.
 * @return Identifier, reserved word or keyword.
 */
LexTokenKind Es30Reserved(LexTokenKind kind, const LexOptions& options, int version) noexcept {
    if (options.profile_ == LexProfile::ESSL) {
        return options.version_ < 300 ? LexTokenKind::IDENTIFIER : LexTokenKind::RESERVED_WORD;
    }

    return options.version_ < version ? LexTokenKind::IDENTIFIER : kind;
}

/**
 * @brief Applies independent core introduction versions without prior reservation.
 * @param kind Candidate keyword.
 * @param options Effective family and version.
 * @param es_version First ESSL keyword version.
 * @param desktop_version First desktop keyword version.
 * @return Active keyword or identifier.
 */
LexTokenKind Nonreserved(
    LexTokenKind      kind,
    const LexOptions& options,
    int               es_version,
    int               desktop_version) noexcept {
    return options.version_ >= (options.profile_ == LexProfile::ESSL ? es_version : desktop_version)
               ? kind
               : LexTokenKind::IDENTIFIER;
}

/**
 * @brief Recognizes precision qualifiers in ES and desktop 130 onward.
 * @param kind Candidate qualifier.
 * @param options Effective language.
 * @return Qualifier or ordinary identifier.
 */
LexTokenKind Precision(LexTokenKind kind, const LexOptions& options) noexcept {
    return options.profile_ == LexProfile::ESSL || options.version_ >= 130
               ? kind
               : LexTokenKind::IDENTIFIER;
}

/**
 * @brief Recognizes nonsquare matrix spellings after language version 110.
 * @param kind Candidate matrix type.
 * @param options Effective language.
 * @return Matrix keyword or ordinary identifier.
 */
LexTokenKind Matrix(LexTokenKind kind, const LexOptions& options) noexcept {
    return options.version_ > 110 ? kind : LexTokenKind::IDENTIFIER;
}

/**
 * @brief Applies double-matrix core, extension and vertex-stage availability.
 * @param kind Candidate double matrix.
 * @param options Effective version, stage and extension bits.
 * @return Matrix keyword, ES reserved word or identifier.
 */
LexTokenKind DoubleMatrix(LexTokenKind kind, const LexOptions& options) noexcept {
    if (options.profile_ == LexProfile::ESSL) {
        return options.version_ >= 300 ? LexTokenKind::RESERVED_WORD : LexTokenKind::IDENTIFIER;
    }

    return options.version_ >= 400 ||
                   (options.version_ >= 150 &&
                    (options.extensions_.Has(LexExtension::GL_ARB_GPU_SHADER_FP64) ||
                     (options.vertex_stage_ &&
                      options.extensions_.Has(LexExtension::GL_ARB_VERTEX_ATTRIB_64BIT))))
               ? kind
               : LexTokenKind::IDENTIFIER;
}

/**
 * @brief Applies first-generation image availability and reservation rules.
 * @param kind Candidate image type.
 * @param options Effective family, version and extension bits.
 * @param es_310 Whether this image dimensionality exists in ESSL 310.
 * @return Image keyword, reserved word or identifier.
 */
LexTokenKind FirstImage(LexTokenKind kind, const LexOptions& options, bool es_310) noexcept {
    const bool es = options.profile_ == LexProfile::ESSL;
    if ((!es && (options.version_ >= 420 ||
                 options.extensions_.Has(LexExtension::GL_ARB_SHADER_IMAGE_LOAD_STORE))) ||
        (es && es_310 && options.version_ >= 310)) {
        return kind;
    }

    return options.version_ >= (es ? 300 : 130) ? LexTokenKind::RESERVED_WORD
                                                : LexTokenKind::IDENTIFIER;
}

/**
 * @brief Applies second-generation image availability and ES reservation rules.
 * @param kind Candidate image type.
 * @param options Effective family, version and extension bits.
 * @return Image keyword, reserved word or identifier.
 */
LexTokenKind SecondImage(LexTokenKind kind, const LexOptions& options) noexcept {
    if (options.profile_ == LexProfile::ESSL) {
        return options.version_ >= 310 ? LexTokenKind::RESERVED_WORD : LexTokenKind::IDENTIFIER;
    }

    return options.version_ >= 420 ||
                   options.extensions_.Has(LexExtension::GL_ARB_SHADER_IMAGE_LOAD_STORE)
               ? kind
               : LexTokenKind::IDENTIFIER;
}

}

/**
 * @brief Resolves a candidate with explicit version and fixed extension-bit tests.
 * @param kind Automaton candidate.
 * @param options Effective language and extension state.
 * @return Active keyword, reserved word or identifier.
 */
LexTokenKind LexResolveKeyword(LexTokenKind kind, const LexOptions& options) noexcept {
    const bool es = options.profile_ == LexProfile::ESSL;
    switch (kind) {
    case LexTokenKind::KW_CONST:
    case LexTokenKind::KW_UNIFORM:
    case LexTokenKind::KW_TILE_IMAGE_EXT:
    case LexTokenKind::KW_IN:
    case LexTokenKind::KW_OUT:
    case LexTokenKind::KW_INOUT:
    case LexTokenKind::KW_BREAK:
    case LexTokenKind::KW_CONTINUE:
    case LexTokenKind::KW_DO:
    case LexTokenKind::KW_FOR:
    case LexTokenKind::KW_WHILE:
    case LexTokenKind::KW_IF:
    case LexTokenKind::KW_ELSE:
    case LexTokenKind::KW_DISCARD:
    case LexTokenKind::KW_RETURN:
    case LexTokenKind::KW_CASE:           return kind;

    case LexTokenKind::KW_TERMINATE_INVOCATION:
        if (!options.extensions_.Has(LexExtension::GL_EXT_TERMINATE_INVOCATION)) {
            return LexTokenKind::IDENTIFIER;
        }
        return kind;

    case LexTokenKind::KW_TERMINATE_RAY_EXT:
    case LexTokenKind::KW_IGNORE_INTERSECTION_EXT:
        if (!options.extensions_.Has(LexExtension::GL_EXT_RAY_TRACING)) {
            return LexTokenKind::IDENTIFIER;
        }
        return kind;

    case LexTokenKind::KW_BUFFER:

        if ((es && options.version_ < 310) ||
            (!es &&
             (options.version_ < 430 &&
              !options.extensions_.Has(LexExtension::GL_ARB_SHADER_STORAGE_BUFFER_OBJECT)))) {
            return LexTokenKind::IDENTIFIER;
        }
        return kind;

    case LexTokenKind::KW_STRUCT: return kind;

    case LexTokenKind::KW_SWITCH:
    case LexTokenKind::KW_DEFAULT:
        if ((es && options.version_ < 300) || (!es && options.version_ < 130)) {
            return LexTokenKind::RESERVED_WORD;
        }
        return kind;

    case LexTokenKind::KW_VOID:
    case LexTokenKind::KW_BOOL:
    case LexTokenKind::KW_FLOAT:
    case LexTokenKind::KW_INT:
    case LexTokenKind::KW_BVEC_2:
    case LexTokenKind::KW_BVEC_3:
    case LexTokenKind::KW_BVEC_4:
    case LexTokenKind::KW_VEC_2:
    case LexTokenKind::KW_VEC_3:
    case LexTokenKind::KW_VEC_4:
    case LexTokenKind::KW_IVEC_2:
    case LexTokenKind::KW_IVEC_3:
    case LexTokenKind::KW_IVEC_4:
    case LexTokenKind::KW_MAT_2:
    case LexTokenKind::KW_MAT_3:
    case LexTokenKind::KW_MAT_4:
    case LexTokenKind::KW_SAMPLER_2_D:
    case LexTokenKind::KW_SAMPLER_CUBE: return kind;

    case LexTokenKind::BOOLEAN_TRUE:
    case LexTokenKind::BOOLEAN_FALSE: return kind;

    case LexTokenKind::KW_SMOOTH:
        if ((es && options.version_ < 300) || (!es && options.version_ < 130)) {
            return LexTokenKind::IDENTIFIER;
        }
        return kind;
    case LexTokenKind::KW_FLAT:
        if (es && options.version_ < 300) {
            return LexTokenKind::RESERVED_WORD;
        } else if (!es && options.version_ < 130) {
            return LexTokenKind::IDENTIFIER;
        }
        return kind;
    case LexTokenKind::KW_CENTROID:
        if (options.version_ < 120) {
            return LexTokenKind::IDENTIFIER;
        }
        return kind;
    case LexTokenKind::KW_INVARIANT:
        if (!es && options.version_ < 120) {
            return LexTokenKind::IDENTIFIER;
        }
        return kind;
    case LexTokenKind::KW_PACKED:
        if ((es && options.version_ < 300) || (!es && options.version_ < 140)) {
            return LexTokenKind::RESERVED_WORD;
        }
        return LexTokenKind::IDENTIFIER;

    case LexTokenKind::KW_RESOURCE: {
        bool reserved = (es && options.version_ >= 300) || (!es && options.version_ >= 420);
        return (reserved ? LexTokenKind::RESERVED_WORD : LexTokenKind::IDENTIFIER);
    }
    case LexTokenKind::KW_SUPERP: {
        bool reserved = es || options.version_ >= 130;
        return (reserved ? LexTokenKind::RESERVED_WORD : LexTokenKind::IDENTIFIER);
    }

    case LexTokenKind::KW_NOPERSPECTIVE:
        if (options.extensions_.Has(LexExtension::GL_NV_SHADER_NOPERSPECTIVE_INTERPOLATION)) {
            return kind;
        }
        return Es30Reserved(kind, options, 130);

    case LexTokenKind::KW_NONUNIFORM_EXT:
        if (options.extensions_.Has(LexExtension::GL_EXT_NONUNIFORM_QUALIFIER)) {
            return kind;
        } else {
            return LexTokenKind::IDENTIFIER;
        }
    case LexTokenKind::KW_ATTRIBUTE:
    case LexTokenKind::KW_VARYING:
        if (es && options.version_ >= 300) {
            return LexTokenKind::RESERVED_WORD;
        }
        return kind;
    case LexTokenKind::KW_RAY_PAYLOAD_NV:
    case LexTokenKind::KW_RAY_PAYLOAD_IN_NV:
    case LexTokenKind::KW_HIT_ATTRIBUTE_NV:
    case LexTokenKind::KW_CALLABLE_DATA_NV:
    case LexTokenKind::KW_CALLABLE_DATA_IN_NV:
    case LexTokenKind::KW_ACCELERATION_STRUCTURE_NV:
        if (false || options.extensions_.Has(LexExtension::GL_NV_RAY_TRACING)) {
            return kind;
        }
        return LexTokenKind::IDENTIFIER;
    case LexTokenKind::KW_ACCELERATION_STRUCTURE_EXT:
        if (false || options.extensions_.Has(LexExtension::GL_EXT_RAY_TRACING) ||
            options.extensions_.Has(LexExtension::GL_EXT_RAY_QUERY) ||
            options.extensions_.Has(LexExtension::GL_NV_DISPLACEMENT_MICROMAP)) {
            return kind;
        }
        return LexTokenKind::IDENTIFIER;
    case LexTokenKind::KW_RAY_PAYLOAD_EXT:
    case LexTokenKind::KW_RAY_PAYLOAD_IN_EXT:
    case LexTokenKind::KW_HIT_ATTRIBUTE_EXT:
    case LexTokenKind::KW_CALLABLE_DATA_EXT:
    case LexTokenKind::KW_CALLABLE_DATA_IN_EXT:
        if (false || options.extensions_.Has(LexExtension::GL_EXT_RAY_TRACING) ||
            options.extensions_.Has(LexExtension::GL_EXT_RAY_QUERY)) {
            return kind;
        }
        return LexTokenKind::IDENTIFIER;
    case LexTokenKind::KW_RAY_QUERY_EXT:
        if (false || (!es && options.version_ >= 460 &&
                      options.extensions_.Has(LexExtension::GL_EXT_RAY_QUERY))) {
            return kind;
        }
        return LexTokenKind::IDENTIFIER;
    case LexTokenKind::KW_ATOMIC_UINT:
        if ((es && options.version_ >= 310) ||
            options.extensions_.Has(LexExtension::GL_ARB_SHADER_ATOMIC_COUNTERS)) {
            return kind;
        }
        return Es30Reserved(kind, options, 420);

    case LexTokenKind::KW_COHERENT:
    case LexTokenKind::KW_DEVICECOHERENT:
    case LexTokenKind::KW_QUEUEFAMILYCOHERENT:
    case LexTokenKind::KW_WORKGROUPCOHERENT:
    case LexTokenKind::KW_SUBGROUPCOHERENT:
    case LexTokenKind::KW_SHADERCALLCOHERENT:
    case LexTokenKind::KW_NONPRIVATE:
    case LexTokenKind::KW_RESTRICT:
    case LexTokenKind::KW_READONLY:
    case LexTokenKind::KW_WRITEONLY:
        if (es && options.version_ >= 310) {
            return kind;
        }
        return Es30Reserved(
            kind,
            options,
            options.extensions_.Has(LexExtension::GL_ARB_SHADER_IMAGE_LOAD_STORE) ? 130 : 420);
    case LexTokenKind::KW_VOLATILE:
        if (es && options.version_ >= 310) {
            return kind;
        }
        if (!false &&
            (es || (options.version_ < 420 &&
                    !options.extensions_.Has(LexExtension::GL_ARB_SHADER_IMAGE_LOAD_STORE)))) {
            return LexTokenKind::RESERVED_WORD;
        }
        return kind;
    case LexTokenKind::KW_NONTEMPORAL:
        if (false) {
            return kind;
        }
        if (options.extensions_.Has(LexExtension::GL_EXT_NONTEMPORAL_KEYWORD)) {
            if (!false) {
                (void)0;
            }
            return kind;
        }

        return LexTokenKind::IDENTIFIER;
    case LexTokenKind::KW_PATCH:
        if (false ||
            (es && (options.version_ >= 320 ||
                    (options.extensions_.Has(LexExtension::GL_EXT_TESSELLATION_SHADER) ||
                     options.extensions_.Has(LexExtension::GL_OES_TESSELLATION_SHADER)))) ||
            (!es && options.extensions_.Has(LexExtension::GL_ARB_TESSELLATION_SHADER))) {
            return kind;
        }

        return Es30Reserved(kind, options, 400);

    case LexTokenKind::KW_SAMPLE: {
        if ((es && options.version_ >= 320) ||
            (options.extensions_.Has(LexExtension::GL_OES_SHADER_MULTISAMPLE_INTERPOLATION) ||
             options.extensions_.Has(LexExtension::GL_ARB_GPU_SHADER5) ||
             options.extensions_.Has(LexExtension::GL_NV_GPU_SHADER5))) {
            return kind;
        }
        return Es30Reserved(kind, options, 400);
    }
    case LexTokenKind::KW_SUBROUTINE: return Es30Reserved(kind, options, 400);

    case LexTokenKind::KW_SHARED:
        if ((es && options.version_ < 300) || (!es && options.version_ < 140)) {
            return LexTokenKind::IDENTIFIER;
        }
        return kind;
    case LexTokenKind::KW_LAYOUT: {
        if ((es && options.version_ < 300) ||
            (!es && options.version_ < 140 &&
             !(options.extensions_.Has(LexExtension::GL_ARB_SHADING_LANGUAGE_420PACK) ||
               options.extensions_.Has(LexExtension::GL_ARB_EXPLICIT_ATTRIB_LOCATION)))) {
            return LexTokenKind::IDENTIFIER;
        }
        return kind;
    }

    case LexTokenKind::KW_HIGHP:
    case LexTokenKind::KW_MEDIUMP:
    case LexTokenKind::KW_LOWP:
    case LexTokenKind::KW_PRECISION: return Precision(kind, options);

    case LexTokenKind::KW_MAT_2X_2:
    case LexTokenKind::KW_MAT_2X_3:
    case LexTokenKind::KW_MAT_2X_4:
    case LexTokenKind::KW_MAT_3X_2:
    case LexTokenKind::KW_MAT_3X_3:
    case LexTokenKind::KW_MAT_3X_4:
    case LexTokenKind::KW_MAT_4X_2:
    case LexTokenKind::KW_MAT_4X_3:
    case LexTokenKind::KW_MAT_4X_4: return Matrix(kind, options);

    case LexTokenKind::KW_DMAT_2:
    case LexTokenKind::KW_DMAT_3:
    case LexTokenKind::KW_DMAT_4:
    case LexTokenKind::KW_DMAT_2X_2:
    case LexTokenKind::KW_DMAT_2X_3:
    case LexTokenKind::KW_DMAT_2X_4:
    case LexTokenKind::KW_DMAT_3X_2:
    case LexTokenKind::KW_DMAT_3X_3:
    case LexTokenKind::KW_DMAT_3X_4:
    case LexTokenKind::KW_DMAT_4X_2:
    case LexTokenKind::KW_DMAT_4X_3:
    case LexTokenKind::KW_DMAT_4X_4: return DoubleMatrix(kind, options);

    case LexTokenKind::KW_IMAGE_1_D:
    case LexTokenKind::KW_IIMAGE_1_D:
    case LexTokenKind::KW_UIMAGE_1_D:
    case LexTokenKind::KW_IMAGE_1_D_ARRAY:
    case LexTokenKind::KW_IIMAGE_1_D_ARRAY:
    case LexTokenKind::KW_UIMAGE_1_D_ARRAY:
    case LexTokenKind::KW_IMAGE_2_D_RECT:
    case LexTokenKind::KW_IIMAGE_2_D_RECT:
    case LexTokenKind::KW_UIMAGE_2_D_RECT:  return FirstImage(kind, options, false);

    case LexTokenKind::KW_I64IMAGE1_D:
    case LexTokenKind::KW_U64IMAGE1_D:
    case LexTokenKind::KW_I64IMAGE1_D_ARRAY:
    case LexTokenKind::KW_U64IMAGE1_D_ARRAY:
    case LexTokenKind::KW_I64IMAGE2_D_RECT:
    case LexTokenKind::KW_U64IMAGE2_D_RECT:

        if (false || options.extensions_.Has(LexExtension::GL_EXT_SHADER_IMAGE_INT64)) {
            return FirstImage(kind, options, false);
        }

        return LexTokenKind::IDENTIFIER;

    case LexTokenKind::KW_IMAGE_BUFFER:
    case LexTokenKind::KW_IIMAGE_BUFFER:
    case LexTokenKind::KW_UIMAGE_BUFFER:

        if ((es && options.version_ >= 320) ||
            (options.extensions_.Has(LexExtension::GL_EXT_TEXTURE_BUFFER) ||
             options.extensions_.Has(LexExtension::GL_OES_TEXTURE_BUFFER))) {
            return kind;
        }
        return FirstImage(kind, options, false);

    case LexTokenKind::KW_I64IMAGE_BUFFER:
    case LexTokenKind::KW_U64IMAGE_BUFFER:

        if (false || options.extensions_.Has(LexExtension::GL_EXT_SHADER_IMAGE_INT64)) {
            if ((es && options.version_ >= 320) ||
                (options.extensions_.Has(LexExtension::GL_EXT_TEXTURE_BUFFER) ||
                 options.extensions_.Has(LexExtension::GL_OES_TEXTURE_BUFFER))) {
                return kind;
            }
            return FirstImage(kind, options, false);
        }

        return LexTokenKind::IDENTIFIER;

    case LexTokenKind::KW_IMAGE_2_D:
    case LexTokenKind::KW_IIMAGE_2_D:
    case LexTokenKind::KW_UIMAGE_2_D:
    case LexTokenKind::KW_IMAGE_3_D:
    case LexTokenKind::KW_IIMAGE_3_D:
    case LexTokenKind::KW_UIMAGE_3_D:
    case LexTokenKind::KW_IMAGE_CUBE:
    case LexTokenKind::KW_IIMAGE_CUBE:
    case LexTokenKind::KW_UIMAGE_CUBE:
    case LexTokenKind::KW_IMAGE_2_D_ARRAY:
    case LexTokenKind::KW_IIMAGE_2_D_ARRAY:
    case LexTokenKind::KW_UIMAGE_2_D_ARRAY: return FirstImage(kind, options, true);

    case LexTokenKind::KW_I64IMAGE2_D:
    case LexTokenKind::KW_U64IMAGE2_D:
    case LexTokenKind::KW_I64IMAGE3_D:
    case LexTokenKind::KW_U64IMAGE3_D:
    case LexTokenKind::KW_I64IMAGE_CUBE:
    case LexTokenKind::KW_U64IMAGE_CUBE:
    case LexTokenKind::KW_I64IMAGE2_D_ARRAY:
    case LexTokenKind::KW_U64IMAGE2_D_ARRAY:

        if (false || options.extensions_.Has(LexExtension::GL_EXT_SHADER_IMAGE_INT64)) {
            return FirstImage(kind, options, true);
        }
        return LexTokenKind::IDENTIFIER;

    case LexTokenKind::KW_IMAGE_CUBE_ARRAY:
    case LexTokenKind::KW_IIMAGE_CUBE_ARRAY:
    case LexTokenKind::KW_UIMAGE_CUBE_ARRAY:

        if ((es && options.version_ >= 320) ||
            (options.extensions_.Has(LexExtension::GL_EXT_TEXTURE_CUBE_MAP_ARRAY) ||
             options.extensions_.Has(LexExtension::GL_OES_TEXTURE_CUBE_MAP_ARRAY))) {
            return kind;
        }
        return SecondImage(kind, options);

    case LexTokenKind::KW_I64IMAGE_CUBE_ARRAY:
    case LexTokenKind::KW_U64IMAGE_CUBE_ARRAY:

        if (false || options.extensions_.Has(LexExtension::GL_EXT_SHADER_IMAGE_INT64)) {
            if ((es && options.version_ >= 320) ||
                (options.extensions_.Has(LexExtension::GL_EXT_TEXTURE_CUBE_MAP_ARRAY) ||
                 options.extensions_.Has(LexExtension::GL_OES_TEXTURE_CUBE_MAP_ARRAY))) {
                return kind;
            }
            return SecondImage(kind, options);
        }

        return LexTokenKind::IDENTIFIER;

    case LexTokenKind::KW_IMAGE_2_DMS:
    case LexTokenKind::KW_IIMAGE_2_DMS:
    case LexTokenKind::KW_UIMAGE_2_DMS:
    case LexTokenKind::KW_IMAGE_2_DMS_ARRAY:
    case LexTokenKind::KW_IIMAGE_2_DMS_ARRAY:
    case LexTokenKind::KW_UIMAGE_2_DMS_ARRAY: return SecondImage(kind, options);

    case LexTokenKind::KW_I64IMAGE2_DMS:
    case LexTokenKind::KW_U64IMAGE2_DMS:
    case LexTokenKind::KW_I64IMAGE2_DMS_ARRAY:
    case LexTokenKind::KW_U64IMAGE2_DMS_ARRAY:

        if (false || options.extensions_.Has(LexExtension::GL_EXT_SHADER_IMAGE_INT64)) {
            return SecondImage(kind, options);
        }

        return LexTokenKind::IDENTIFIER;

    case LexTokenKind::KW_DOUBLE:
    case LexTokenKind::KW_DVEC_2:
    case LexTokenKind::KW_DVEC_3:
    case LexTokenKind::KW_DVEC_4:

        if (es || options.version_ < 150 ||
            (!false && (options.version_ < 400 &&
                        !options.extensions_.Has(LexExtension::GL_ARB_GPU_SHADER_FP64) &&
                        (options.version_ < 410 &&
                         !options.extensions_.Has(LexExtension::GL_ARB_VERTEX_ATTRIB_64BIT))))) {
            return LexTokenKind::RESERVED_WORD;
        }
        return kind;

    case LexTokenKind::KW_INT64_T:
    case LexTokenKind::KW_UINT64_T:
    case LexTokenKind::KW_I64VEC2:
    case LexTokenKind::KW_I64VEC3:
    case LexTokenKind::KW_I64VEC4:
    case LexTokenKind::KW_U64VEC2:
    case LexTokenKind::KW_U64VEC3:
    case LexTokenKind::KW_U64VEC4:

        if (false || options.extensions_.Has(LexExtension::GL_ARB_GPU_SHADER_INT64) ||
            options.extensions_.Has(LexExtension::GL_EXT_SHADER_EXPLICIT_ARITHMETIC_TYPES) ||
            options.extensions_.Has(LexExtension::GL_NV_GPU_SHADER5) ||
            options.extensions_.Has(LexExtension::GL_EXT_SHADER_EXPLICIT_ARITHMETIC_TYPES_INT64)) {
            return kind;
        }
        return LexTokenKind::IDENTIFIER;

    case LexTokenKind::KW_INT8_T:
    case LexTokenKind::KW_UINT8_T:
    case LexTokenKind::KW_I8VEC2:
    case LexTokenKind::KW_I8VEC3:
    case LexTokenKind::KW_I8VEC4:
    case LexTokenKind::KW_U8VEC2:
    case LexTokenKind::KW_U8VEC3:
    case LexTokenKind::KW_U8VEC4:

        if (false ||
            options.extensions_.Has(LexExtension::GL_EXT_SHADER_EXPLICIT_ARITHMETIC_TYPES) ||
            options.extensions_.Has(LexExtension::GL_EXT_SHADER_8BIT_STORAGE) ||
            options.extensions_.Has(LexExtension::GL_NV_GPU_SHADER5) ||
            options.extensions_.Has(LexExtension::GL_EXT_SHADER_EXPLICIT_ARITHMETIC_TYPES_INT8)) {
            return kind;
        }
        return LexTokenKind::IDENTIFIER;

    case LexTokenKind::KW_INT16_T:
    case LexTokenKind::KW_UINT16_T:
    case LexTokenKind::KW_I16VEC2:
    case LexTokenKind::KW_I16VEC3:
    case LexTokenKind::KW_I16VEC4:
    case LexTokenKind::KW_U16VEC2:
    case LexTokenKind::KW_U16VEC3:
    case LexTokenKind::KW_U16VEC4:

        if (false || options.extensions_.Has(LexExtension::GL_AMD_GPU_SHADER_INT16) ||
            options.extensions_.Has(LexExtension::GL_EXT_SHADER_16BIT_STORAGE) ||
            options.extensions_.Has(LexExtension::GL_EXT_SHADER_EXPLICIT_ARITHMETIC_TYPES) ||
            options.extensions_.Has(LexExtension::GL_NV_GPU_SHADER5) ||
            options.extensions_.Has(LexExtension::GL_EXT_SHADER_EXPLICIT_ARITHMETIC_TYPES_INT16)) {
            return kind;
        }
        return LexTokenKind::IDENTIFIER;
    case LexTokenKind::KW_INT32_T:
    case LexTokenKind::KW_UINT32_T:
    case LexTokenKind::KW_I32VEC2:
    case LexTokenKind::KW_I32VEC3:
    case LexTokenKind::KW_I32VEC4:
    case LexTokenKind::KW_U32VEC2:
    case LexTokenKind::KW_U32VEC3:
    case LexTokenKind::KW_U32VEC4:

        if (false ||
            options.extensions_.Has(LexExtension::GL_EXT_SHADER_EXPLICIT_ARITHMETIC_TYPES) ||
            options.extensions_.Has(LexExtension::GL_NV_GPU_SHADER5) ||
            options.extensions_.Has(LexExtension::GL_EXT_SHADER_EXPLICIT_ARITHMETIC_TYPES_INT32)) {
            return kind;
        }
        return LexTokenKind::IDENTIFIER;
    case LexTokenKind::KW_FLOAT32_T:
    case LexTokenKind::KW_F32VEC2:
    case LexTokenKind::KW_F32VEC3:
    case LexTokenKind::KW_F32VEC4:

        if (false ||
            options.extensions_.Has(LexExtension::GL_EXT_SHADER_EXPLICIT_ARITHMETIC_TYPES) ||
            options.extensions_.Has(LexExtension::GL_NV_GPU_SHADER5) ||
            options.extensions_.Has(
                LexExtension::GL_EXT_SHADER_EXPLICIT_ARITHMETIC_TYPES_FLOAT32)) {
            return kind;
        }
        return LexTokenKind::IDENTIFIER;
    case LexTokenKind::KW_F32MAT2:
    case LexTokenKind::KW_F32MAT3:
    case LexTokenKind::KW_F32MAT4:
    case LexTokenKind::KW_F32MAT2X2:
    case LexTokenKind::KW_F32MAT2X3:
    case LexTokenKind::KW_F32MAT2X4:
    case LexTokenKind::KW_F32MAT3X2:
    case LexTokenKind::KW_F32MAT3X3:
    case LexTokenKind::KW_F32MAT3X4:
    case LexTokenKind::KW_F32MAT4X2:
    case LexTokenKind::KW_F32MAT4X3:
    case LexTokenKind::KW_F32MAT4X4:

        if (false ||
            options.extensions_.Has(LexExtension::GL_EXT_SHADER_EXPLICIT_ARITHMETIC_TYPES) ||
            options.extensions_.Has(
                LexExtension::GL_EXT_SHADER_EXPLICIT_ARITHMETIC_TYPES_FLOAT32)) {
            return kind;
        }
        return LexTokenKind::IDENTIFIER;

    case LexTokenKind::KW_FLOAT64_T:
    case LexTokenKind::KW_F64VEC2:
    case LexTokenKind::KW_F64VEC3:
    case LexTokenKind::KW_F64VEC4:

        if (false ||
            options.extensions_.Has(LexExtension::GL_EXT_SHADER_EXPLICIT_ARITHMETIC_TYPES) ||
            (options.extensions_.Has(LexExtension::GL_NV_GPU_SHADER5) &&
             options.extensions_.Has(LexExtension::GL_ARB_GPU_SHADER_FP64)) ||
            options.extensions_.Has(
                LexExtension::GL_EXT_SHADER_EXPLICIT_ARITHMETIC_TYPES_FLOAT64)) {
            return kind;
        }
        return LexTokenKind::IDENTIFIER;
    case LexTokenKind::KW_F64MAT2:
    case LexTokenKind::KW_F64MAT3:
    case LexTokenKind::KW_F64MAT4:
    case LexTokenKind::KW_F64MAT2X2:
    case LexTokenKind::KW_F64MAT2X3:
    case LexTokenKind::KW_F64MAT2X4:
    case LexTokenKind::KW_F64MAT3X2:
    case LexTokenKind::KW_F64MAT3X3:
    case LexTokenKind::KW_F64MAT3X4:
    case LexTokenKind::KW_F64MAT4X2:
    case LexTokenKind::KW_F64MAT4X3:
    case LexTokenKind::KW_F64MAT4X4:

        if (false ||
            options.extensions_.Has(LexExtension::GL_EXT_SHADER_EXPLICIT_ARITHMETIC_TYPES) ||
            options.extensions_.Has(
                LexExtension::GL_EXT_SHADER_EXPLICIT_ARITHMETIC_TYPES_FLOAT64)) {
            return kind;
        }
        return LexTokenKind::IDENTIFIER;

    case LexTokenKind::KW_FLOAT16_T:
    case LexTokenKind::KW_F16VEC2:
    case LexTokenKind::KW_F16VEC3:
    case LexTokenKind::KW_F16VEC4:

        if (false || options.extensions_.Has(LexExtension::GL_AMD_GPU_SHADER_HALF_FLOAT) ||
            options.extensions_.Has(LexExtension::GL_EXT_SHADER_16BIT_STORAGE) ||
            options.extensions_.Has(LexExtension::GL_EXT_SHADER_EXPLICIT_ARITHMETIC_TYPES) ||
            options.extensions_.Has(LexExtension::GL_NV_GPU_SHADER5) ||
            options.extensions_.Has(
                LexExtension::GL_EXT_SHADER_EXPLICIT_ARITHMETIC_TYPES_FLOAT16)) {
            return kind;
        }

        return LexTokenKind::IDENTIFIER;

    case LexTokenKind::KW_F16MAT2:
    case LexTokenKind::KW_F16MAT3:
    case LexTokenKind::KW_F16MAT4:
    case LexTokenKind::KW_F16MAT2X2:
    case LexTokenKind::KW_F16MAT2X3:
    case LexTokenKind::KW_F16MAT2X4:
    case LexTokenKind::KW_F16MAT3X2:
    case LexTokenKind::KW_F16MAT3X3:
    case LexTokenKind::KW_F16MAT3X4:
    case LexTokenKind::KW_F16MAT4X2:
    case LexTokenKind::KW_F16MAT4X3:
    case LexTokenKind::KW_F16MAT4X4:

        if (false || options.extensions_.Has(LexExtension::GL_AMD_GPU_SHADER_HALF_FLOAT) ||
            options.extensions_.Has(LexExtension::GL_EXT_SHADER_EXPLICIT_ARITHMETIC_TYPES) ||
            options.extensions_.Has(
                LexExtension::GL_EXT_SHADER_EXPLICIT_ARITHMETIC_TYPES_FLOAT16)) {
            return kind;
        }

        return LexTokenKind::IDENTIFIER;

    case LexTokenKind::KW_BFLOAT16_T:
    case LexTokenKind::KW_BF16VEC2:
    case LexTokenKind::KW_BF16VEC3:
    case LexTokenKind::KW_BF16VEC4:

        if (false || options.extensions_.Has(LexExtension::GL_EXT_BFLOAT16)) {
            return kind;
        }

        return LexTokenKind::IDENTIFIER;

    case LexTokenKind::KW_FLOATE5M2_T:
    case LexTokenKind::KW_FE5M2VEC2:
    case LexTokenKind::KW_FE5M2VEC3:
    case LexTokenKind::KW_FE5M2VEC4:

        if (false || options.extensions_.Has(LexExtension::GL_EXT_FLOAT_E5M2)) {
            return kind;
        }

        return LexTokenKind::IDENTIFIER;

    case LexTokenKind::KW_FLOATE4M3_T:
    case LexTokenKind::KW_FE4M3VEC2:
    case LexTokenKind::KW_FE4M3VEC3:
    case LexTokenKind::KW_FE4M3VEC4:

        if (false || options.extensions_.Has(LexExtension::GL_EXT_FLOAT_E4M3)) {
            return kind;
        }

        return LexTokenKind::IDENTIFIER;

    case LexTokenKind::KW_SAMPLER_CUBE_ARRAY:
    case LexTokenKind::KW_SAMPLER_CUBE_ARRAY_SHADOW:
    case LexTokenKind::KW_ISAMPLER_CUBE_ARRAY:
    case LexTokenKind::KW_USAMPLER_CUBE_ARRAY:

        if ((es && options.version_ >= 320) ||
            (options.extensions_.Has(LexExtension::GL_EXT_TEXTURE_CUBE_MAP_ARRAY) ||
             options.extensions_.Has(LexExtension::GL_OES_TEXTURE_CUBE_MAP_ARRAY))) {
            return kind;
        }
        if (es || (options.version_ < 400 &&
                   !options.extensions_.Has(LexExtension::GL_ARB_TEXTURE_CUBE_MAP_ARRAY) &&
                   !(options.extensions_.Has(LexExtension::GL_ARB_GPU_SHADER5) ||
                     options.extensions_.Has(LexExtension::GL_NV_GPU_SHADER5)))) {
            return LexTokenKind::RESERVED_WORD;
        }
        return kind;

    case LexTokenKind::KW_TEXTURE_CUBE_ARRAY:
    case LexTokenKind::KW_ITEXTURE_CUBE_ARRAY:
    case LexTokenKind::KW_UTEXTURE_CUBE_ARRAY:
        if (options.target_ >= GLSL_TARGET_VULKAN_1_0) {
            return kind;
        } else {
            return LexTokenKind::IDENTIFIER;
        }

    case LexTokenKind::KW_UINT:
    case LexTokenKind::KW_UVEC_2:
    case LexTokenKind::KW_UVEC_3:
    case LexTokenKind::KW_UVEC_4:
    case LexTokenKind::KW_SAMPLER_CUBE_SHADOW:
    case LexTokenKind::KW_SAMPLER_2_D_ARRAY:
    case LexTokenKind::KW_SAMPLER_2_D_ARRAY_SHADOW:
    case LexTokenKind::KW_ISAMPLER_2_D:
    case LexTokenKind::KW_ISAMPLER_3_D:
    case LexTokenKind::KW_ISAMPLER_CUBE:
    case LexTokenKind::KW_ISAMPLER_2_D_ARRAY:
    case LexTokenKind::KW_USAMPLER_2_D:
    case LexTokenKind::KW_USAMPLER_3_D:
    case LexTokenKind::KW_USAMPLER_CUBE:
    case LexTokenKind::KW_USAMPLER_2_D_ARRAY:

        if (kind == LexTokenKind::KW_SAMPLER_2_D_ARRAY ||
            kind == LexTokenKind::KW_SAMPLER_2_D_ARRAY_SHADOW) {
            if (!es && (options.extensions_.Has(LexExtension::GL_EXT_TEXTURE_ARRAY) || false)) {
                return kind;
            }
        }

        return Nonreserved(kind, options, 300, 130);

    case LexTokenKind::KW_SAMPLER_3_D:

        if (es && options.version_ < 300) {
            if (!options.extensions_.Has(LexExtension::GL_OES_TEXTURE_3_D)) {
                return LexTokenKind::RESERVED_WORD;
            }
        }

        return kind;

    case LexTokenKind::KW_SAMPLER_2_D_SHADOW:

        if (es && options.version_ < 300) {
            if (!options.extensions_.Has(LexExtension::GL_EXT_SHADOW_SAMPLERS)) {
                return LexTokenKind::RESERVED_WORD;
            }
        }

        return kind;

    case LexTokenKind::KW_TEXTURE2_D:
    case LexTokenKind::KW_TEXTURE_CUBE:
    case LexTokenKind::KW_TEXTURE2_D_ARRAY:
    case LexTokenKind::KW_ITEXTURE2_D:
    case LexTokenKind::KW_ITEXTURE3_D:
    case LexTokenKind::KW_ITEXTURE_CUBE:
    case LexTokenKind::KW_ITEXTURE2_D_ARRAY:
    case LexTokenKind::KW_UTEXTURE2_D:
    case LexTokenKind::KW_UTEXTURE3_D:
    case LexTokenKind::KW_UTEXTURE_CUBE:
    case LexTokenKind::KW_UTEXTURE2_D_ARRAY:
    case LexTokenKind::KW_TEXTURE3_D:
    case LexTokenKind::KW_SAMPLER:
    case LexTokenKind::KW_SAMPLER_SHADOW:
        if (options.target_ >= GLSL_TARGET_VULKAN_1_0) {
            return kind;
        } else {
            return LexTokenKind::IDENTIFIER;
        }

    case LexTokenKind::KW_ISAMPLER_1_D:
    case LexTokenKind::KW_ISAMPLER_1_D_ARRAY:
    case LexTokenKind::KW_SAMPLER_1_D_ARRAY_SHADOW:
    case LexTokenKind::KW_USAMPLER_1_D:
    case LexTokenKind::KW_USAMPLER_1_D_ARRAY:

        if (kind == LexTokenKind::KW_SAMPLER_1_D_ARRAY_SHADOW) {
            if (!es && (options.extensions_.Has(LexExtension::GL_EXT_TEXTURE_ARRAY) || false)) {
                return kind;
            }
        }

        return Es30Reserved(kind, options, 130);
    case LexTokenKind::KW_ISAMPLER_2_D_RECT:
    case LexTokenKind::KW_USAMPLER_2_D_RECT: return Es30Reserved(kind, options, 140);

    case LexTokenKind::KW_SAMPLER_BUFFER:

        if ((es && options.version_ >= 320) ||
            (options.extensions_.Has(LexExtension::GL_EXT_TEXTURE_BUFFER) ||
             options.extensions_.Has(LexExtension::GL_OES_TEXTURE_BUFFER))) {
            return kind;
        }
        return Es30Reserved(kind, options, 130);

    case LexTokenKind::KW_ISAMPLER_BUFFER:
    case LexTokenKind::KW_USAMPLER_BUFFER:

        if ((es && options.version_ >= 320) ||
            (options.extensions_.Has(LexExtension::GL_EXT_TEXTURE_BUFFER) ||
             options.extensions_.Has(LexExtension::GL_OES_TEXTURE_BUFFER))) {
            return kind;
        }
        return Es30Reserved(kind, options, 140);

    case LexTokenKind::KW_SAMPLER_2_DMS:
    case LexTokenKind::KW_ISAMPLER_2_DMS:
    case LexTokenKind::KW_USAMPLER_2_DMS:

        if (es && options.version_ >= 310) {
            return kind;
        }
        if (!es && (options.version_ > 140 ||
                    (options.version_ == 140 &&
                     (options.extensions_.Has(LexExtension::GL_ARB_TEXTURE_MULTISAMPLE))))) {
            return kind;
        }
        return Es30Reserved(kind, options, 150);

    case LexTokenKind::KW_SAMPLER_2_DMS_ARRAY:
    case LexTokenKind::KW_ISAMPLER_2_DMS_ARRAY:
    case LexTokenKind::KW_USAMPLER_2_DMS_ARRAY:

        if ((es && options.version_ >= 320) ||
            (options.extensions_.Has(LexExtension::GL_OES_TEXTURE_STORAGE_MULTISAMPLE_2D_ARRAY))) {
            return kind;
        }
        if (!es && (options.version_ > 140 ||
                    (options.version_ == 140 &&
                     (options.extensions_.Has(LexExtension::GL_ARB_TEXTURE_MULTISAMPLE))))) {
            return kind;
        }
        return Es30Reserved(kind, options, 150);

    case LexTokenKind::KW_SAMPLER_1_D:
    case LexTokenKind::KW_SAMPLER_1_D_SHADOW:

        if (es) {
            return LexTokenKind::RESERVED_WORD;
        }
        return kind;

    case LexTokenKind::KW_SAMPLER_2_D_RECT:
    case LexTokenKind::KW_SAMPLER_2_D_RECT_SHADOW:

        if (es) {
            return LexTokenKind::RESERVED_WORD;
        } else if (
            options.version_ < 140 && !false &&
            !options.extensions_.Has(LexExtension::GL_ARB_TEXTURE_RECTANGLE)) {
            if (false) {
                (void)0;
            } else {
                return LexTokenKind::RESERVED_WORD;
            }
        }

        return kind;

    case LexTokenKind::KW_SAMPLER_1_D_ARRAY:

        if (es && options.version_ == 300) {
            return LexTokenKind::RESERVED_WORD;
        } else if (
            (es && options.version_ < 300) ||
            ((!es && options.version_ < 130) && !false &&
             !options.extensions_.Has(LexExtension::GL_EXT_TEXTURE_ARRAY))) {
            return LexTokenKind::IDENTIFIER;
        }
        return kind;

    case LexTokenKind::KW_SAMPLER_EXTERNAL_OES:

        if (false || options.extensions_.Has(LexExtension::GL_OES_EGL_IMAGE_EXTERNAL) ||
            options.extensions_.Has(LexExtension::GL_OES_EGL_IMAGE_EXTERNAL_ESSL3)) {
            return kind;
        }
        return LexTokenKind::IDENTIFIER;

    case LexTokenKind::KW_SAMPLER_EXTERNAL2_DY2_YEXT:

        if (false || options.extensions_.Has(LexExtension::GL_EXT_YUV_TARGET)) {
            return kind;
        }
        return LexTokenKind::IDENTIFIER;

    case LexTokenKind::KW_ITEXTURE1_D_ARRAY:
    case LexTokenKind::KW_UTEXTURE1_D:
    case LexTokenKind::KW_ITEXTURE1_D:
    case LexTokenKind::KW_UTEXTURE1_D_ARRAY:
    case LexTokenKind::KW_TEXTURE_BUFFER:
    case LexTokenKind::KW_ITEXTURE2_D_RECT:
    case LexTokenKind::KW_UTEXTURE2_D_RECT:
    case LexTokenKind::KW_ITEXTURE_BUFFER:
    case LexTokenKind::KW_UTEXTURE_BUFFER:
    case LexTokenKind::KW_TEXTURE2_DMS:
    case LexTokenKind::KW_ITEXTURE2_DMS:
    case LexTokenKind::KW_UTEXTURE2_DMS:
    case LexTokenKind::KW_TEXTURE2_DMS_ARRAY:
    case LexTokenKind::KW_ITEXTURE2_DMS_ARRAY:
    case LexTokenKind::KW_UTEXTURE2_DMS_ARRAY:
    case LexTokenKind::KW_TEXTURE1_D:
    case LexTokenKind::KW_TEXTURE2_D_RECT:
    case LexTokenKind::KW_TEXTURE1_D_ARRAY:
        if (options.target_ >= GLSL_TARGET_VULKAN_1_0) {
            return kind;
        } else {
            return LexTokenKind::IDENTIFIER;
        }

    case LexTokenKind::KW_SUBPASS_INPUT:
    case LexTokenKind::KW_SUBPASS_INPUT_MS:
    case LexTokenKind::KW_ISUBPASS_INPUT:
    case LexTokenKind::KW_ISUBPASS_INPUT_MS:
    case LexTokenKind::KW_USUBPASS_INPUT:
    case LexTokenKind::KW_USUBPASS_INPUT_MS:
    case LexTokenKind::KW_ATTACHMENT_EXT:
    case LexTokenKind::KW_IATTACHMENT_EXT:
    case LexTokenKind::KW_UATTACHMENT_EXT:
        if (options.target_ >= GLSL_TARGET_VULKAN_1_0) {
            return kind;
        } else {
            return LexTokenKind::IDENTIFIER;
        }

    case LexTokenKind::KW_F16SAMPLER1_D:
    case LexTokenKind::KW_F16SAMPLER2_D:
    case LexTokenKind::KW_F16SAMPLER3_D:
    case LexTokenKind::KW_F16SAMPLER2_D_RECT:
    case LexTokenKind::KW_F16SAMPLER_CUBE:
    case LexTokenKind::KW_F16SAMPLER1_D_ARRAY:
    case LexTokenKind::KW_F16SAMPLER2_D_ARRAY:
    case LexTokenKind::KW_F16SAMPLER_CUBE_ARRAY:
    case LexTokenKind::KW_F16SAMPLER_BUFFER:
    case LexTokenKind::KW_F16SAMPLER2_DMS:
    case LexTokenKind::KW_F16SAMPLER2_DMS_ARRAY:
    case LexTokenKind::KW_F16SAMPLER1_D_SHADOW:
    case LexTokenKind::KW_F16SAMPLER2_D_SHADOW:
    case LexTokenKind::KW_F16SAMPLER1_D_ARRAY_SHADOW:
    case LexTokenKind::KW_F16SAMPLER2_D_ARRAY_SHADOW:
    case LexTokenKind::KW_F16SAMPLER2_D_RECT_SHADOW:
    case LexTokenKind::KW_F16SAMPLER_CUBE_SHADOW:
    case LexTokenKind::KW_F16SAMPLER_CUBE_ARRAY_SHADOW:

    case LexTokenKind::KW_F16IMAGE1_D:
    case LexTokenKind::KW_F16IMAGE2_D:
    case LexTokenKind::KW_F16IMAGE3_D:
    case LexTokenKind::KW_F16IMAGE2_D_RECT:
    case LexTokenKind::KW_F16IMAGE_CUBE:
    case LexTokenKind::KW_F16IMAGE1_D_ARRAY:
    case LexTokenKind::KW_F16IMAGE2_D_ARRAY:
    case LexTokenKind::KW_F16IMAGE_CUBE_ARRAY:
    case LexTokenKind::KW_F16IMAGE_BUFFER:
    case LexTokenKind::KW_F16IMAGE2_DMS:
    case LexTokenKind::KW_F16IMAGE2_DMS_ARRAY:

    case LexTokenKind::KW_F16TEXTURE1_D:
    case LexTokenKind::KW_F16TEXTURE2_D:
    case LexTokenKind::KW_F16TEXTURE3_D:
    case LexTokenKind::KW_F16TEXTURE2_D_RECT:
    case LexTokenKind::KW_F16TEXTURE_CUBE:
    case LexTokenKind::KW_F16TEXTURE1_D_ARRAY:
    case LexTokenKind::KW_F16TEXTURE2_D_ARRAY:
    case LexTokenKind::KW_F16TEXTURE_CUBE_ARRAY:
    case LexTokenKind::KW_F16TEXTURE_BUFFER:
    case LexTokenKind::KW_F16TEXTURE2_DMS:
    case LexTokenKind::KW_F16TEXTURE2_DMS_ARRAY:

    case LexTokenKind::KW_F16SUBPASS_INPUT:
    case LexTokenKind::KW_F16SUBPASS_INPUT_MS:

        if (false || options.extensions_.Has(LexExtension::GL_AMD_GPU_SHADER_HALF_FLOAT_FETCH)) {
            return kind;
        }
        return LexTokenKind::IDENTIFIER;

    case LexTokenKind::KW_EXPLICIT_INTERP_AMD:
        if (options.extensions_.Has(LexExtension::GL_AMD_SHADER_EXPLICIT_VERTEX_PARAMETER)) {
            return kind;
        }
        return LexTokenKind::IDENTIFIER;

    case LexTokenKind::KW_PERVERTEX_NV:
        if ((!es && options.version_ >= 450) ||
            options.extensions_.Has(LexExtension::GL_NV_FRAGMENT_SHADER_BARYCENTRIC)) {
            return kind;
        }
        return LexTokenKind::IDENTIFIER;

    case LexTokenKind::KW_PERVERTEX_EXT:
        if ((!es && options.version_ >= 450) ||
            options.extensions_.Has(LexExtension::GL_EXT_FRAGMENT_SHADER_BARYCENTRIC)) {
            return kind;
        }
        return LexTokenKind::IDENTIFIER;

    case LexTokenKind::KW_PRECISE:
        if ((es && (options.version_ >= 320 ||
                    (options.extensions_.Has(LexExtension::GL_EXT_GPU_SHADER5) ||
                     options.extensions_.Has(LexExtension::GL_OES_GPU_SHADER5)))) ||
            (!es && (options.version_ >= 400 ||
                     (options.extensions_.Has(LexExtension::GL_ARB_GPU_SHADER5) ||
                      options.extensions_.Has(LexExtension::GL_NV_GPU_SHADER5))))) {
            return kind;
        }
        if (es && options.version_ == 310) {
            return LexTokenKind::RESERVED_WORD;
            return kind;
        }

        return LexTokenKind::IDENTIFIER;

    case LexTokenKind::KW_PERPRIMITIVE_NV:
    case LexTokenKind::KW_PERVIEW_NV:
    case LexTokenKind::KW_TASK_NV:
        if (false || options.extensions_.Has(LexExtension::GL_NV_MESH_SHADER)) {
            return kind;
        }
        return LexTokenKind::IDENTIFIER;

    case LexTokenKind::KW_PERPRIMITIVE_EXT:
    case LexTokenKind::KW_TASK_PAYLOAD_SHARED_EXT:
        if (false || options.extensions_.Has(LexExtension::GL_EXT_MESH_SHADER)) {
            return kind;
        }
        return LexTokenKind::IDENTIFIER;

    case LexTokenKind::KW_FCOOPMAT_NV:

        if (false || options.extensions_.Has(LexExtension::GL_NV_COOPERATIVE_MATRIX)) {
            return kind;
        }
        return LexTokenKind::IDENTIFIER;

    case LexTokenKind::KW_UCOOPMAT_NV:
    case LexTokenKind::KW_ICOOPMAT_NV:

        if (false || options.extensions_.Has(LexExtension::GL_NV_INTEGER_COOPERATIVE_MATRIX)) {
            return kind;
        }
        return LexTokenKind::IDENTIFIER;
    case LexTokenKind::KW_TENSOR_ARM:

        if (false || options.extensions_.Has(LexExtension::GL_ARM_TENSORS)) {
            return kind;
        }
        return LexTokenKind::IDENTIFIER;

    case LexTokenKind::KW_COOPMAT:

        if (false || options.extensions_.Has(LexExtension::GL_KHR_COOPERATIVE_MATRIX)) {
            return kind;
        }
        return LexTokenKind::IDENTIFIER;

    case LexTokenKind::KW_COOPVEC_NV:

        if (false || options.extensions_.Has(LexExtension::GL_NV_COOPERATIVE_VECTOR)) {
            return kind;
        }
        return LexTokenKind::IDENTIFIER;

    case LexTokenKind::KW_DEMOTE:
        if (options.extensions_.Has(LexExtension::GL_EXT_DEMOTE_TO_HELPER_INVOCATION)) {
            return kind;
        } else {
            return LexTokenKind::IDENTIFIER;
        }

    case LexTokenKind::KW_SPIRV_INSTRUCTION:
    case LexTokenKind::KW_SPIRV_EXECUTION_MODE:
    case LexTokenKind::KW_SPIRV_EXECUTION_MODE_ID:
    case LexTokenKind::KW_SPIRV_DECORATE:
    case LexTokenKind::KW_SPIRV_DECORATE_ID:
    case LexTokenKind::KW_SPIRV_DECORATE_STRING:
    case LexTokenKind::KW_SPIRV_TYPE:
    case LexTokenKind::KW_SPIRV_STORAGE_CLASS:
    case LexTokenKind::KW_SPIRV_BY_REFERENCE:
    case LexTokenKind::KW_SPIRV_LITERAL:
        if (false || options.extensions_.Has(LexExtension::GL_EXT_SPIRV_INTRINSICS)) {
            return kind;
        }
        return LexTokenKind::IDENTIFIER;

    case LexTokenKind::KW_HIT_OBJECT_NV:
        if (false || (!es && options.version_ >= 460 &&
                      options.extensions_.Has(LexExtension::GL_NV_SHADER_INVOCATION_REORDER))) {
            return kind;
        }
        return LexTokenKind::IDENTIFIER;

    case LexTokenKind::KW_HIT_OBJECT_ATTRIBUTE_NV:
        if (false || (!es && options.version_ >= 460 &&
                      options.extensions_.Has(LexExtension::GL_NV_SHADER_INVOCATION_REORDER))) {
            return kind;
        }
        return LexTokenKind::IDENTIFIER;

    case LexTokenKind::KW_FUNCTION:
    case LexTokenKind::KW_TENSOR_LAYOUT_NV:
    case LexTokenKind::KW_TENSOR_VIEW_NV:

        if (false || options.extensions_.Has(LexExtension::GL_NV_COOPERATIVE_MATRIX2)) {
            return kind;
        }
        return LexTokenKind::IDENTIFIER;

    default: (void)0; return LexTokenKind::IDENTIFIER;
    }
}

}
