/**
 * @file lex-token-kind.cc
 * @brief Generated static token names and classifications.
 */

#include "lex-token-kind.h"

namespace GLSL {

/**
 * @brief Returns a static name without allocation.
 * @param kind Concrete token kind.
 * @return Stable enum spelling, or INVALID_TOKEN_KIND for an unknown value.
 */
std::string_view LexTokenKindName(LexTokenKind kind) noexcept {
    switch (kind) {
    case LexTokenKind::END_OF_INPUT:                    return "END_OF_INPUT";
    case LexTokenKind::IDENTIFIER:                      return "IDENTIFIER";
    case LexTokenKind::RESERVED_WORD:                   return "RESERVED_WORD";
    case LexTokenKind::BOOLEAN_TRUE:                    return "BOOLEAN_TRUE";
    case LexTokenKind::BOOLEAN_FALSE:                   return "BOOLEAN_FALSE";
    case LexTokenKind::INTEGER_LITERAL:                 return "INTEGER_LITERAL";
    case LexTokenKind::UNSIGNED_INTEGER_LITERAL:        return "UNSIGNED_INTEGER_LITERAL";
    case LexTokenKind::FLOAT_LITERAL:                   return "FLOAT_LITERAL";
    case LexTokenKind::DOUBLE_LITERAL:                  return "DOUBLE_LITERAL";
    case LexTokenKind::FLOAT_16_LITERAL:                return "FLOAT_16_LITERAL";
    case LexTokenKind::INTEGER_16_LITERAL:              return "INTEGER_16_LITERAL";
    case LexTokenKind::UNSIGNED_INTEGER_16_LITERAL:     return "UNSIGNED_INTEGER_16_LITERAL";
    case LexTokenKind::INTEGER_64_LITERAL:              return "INTEGER_64_LITERAL";
    case LexTokenKind::UNSIGNED_INTEGER_64_LITERAL:     return "UNSIGNED_INTEGER_64_LITERAL";
    case LexTokenKind::STRING_LITERAL:                  return "STRING_LITERAL";
    case LexTokenKind::WHITESPACE:                      return "WHITESPACE";
    case LexTokenKind::LINE_COMMENT:                    return "LINE_COMMENT";
    case LexTokenKind::BLOCK_COMMENT:                   return "BLOCK_COMMENT";
    case LexTokenKind::LINE_CONTINUATION:               return "LINE_CONTINUATION";
    case LexTokenKind::PREPROCESSOR_DIRECTIVE:          return "PREPROCESSOR_DIRECTIVE";
    case LexTokenKind::LEFT_PAREN:                      return "LEFT_PAREN";
    case LexTokenKind::RIGHT_PAREN:                     return "RIGHT_PAREN";
    case LexTokenKind::LEFT_BRACKET:                    return "LEFT_BRACKET";
    case LexTokenKind::RIGHT_BRACKET:                   return "RIGHT_BRACKET";
    case LexTokenKind::LEFT_BRACE:                      return "LEFT_BRACE";
    case LexTokenKind::RIGHT_BRACE:                     return "RIGHT_BRACE";
    case LexTokenKind::SEMICOLON:                       return "SEMICOLON";
    case LexTokenKind::COMMA:                           return "COMMA";
    case LexTokenKind::DOT:                             return "DOT";
    case LexTokenKind::COLON:                           return "COLON";
    case LexTokenKind::QUESTION:                        return "QUESTION";
    case LexTokenKind::PLUS:                            return "PLUS";
    case LexTokenKind::MINUS:                           return "MINUS";
    case LexTokenKind::STAR:                            return "STAR";
    case LexTokenKind::SLASH:                           return "SLASH";
    case LexTokenKind::PERCENT:                         return "PERCENT";
    case LexTokenKind::BITWISE_NOT:                     return "BITWISE_NOT";
    case LexTokenKind::LOGICAL_NOT:                     return "LOGICAL_NOT";
    case LexTokenKind::BITWISE_AND:                     return "BITWISE_AND";
    case LexTokenKind::BITWISE_OR:                      return "BITWISE_OR";
    case LexTokenKind::BITWISE_XOR:                     return "BITWISE_XOR";
    case LexTokenKind::ASSIGN:                          return "ASSIGN";
    case LexTokenKind::LESS:                            return "LESS";
    case LexTokenKind::GREATER:                         return "GREATER";
    case LexTokenKind::INCREMENT:                       return "INCREMENT";
    case LexTokenKind::DECREMENT:                       return "DECREMENT";
    case LexTokenKind::SHIFT_LEFT:                      return "SHIFT_LEFT";
    case LexTokenKind::SHIFT_RIGHT:                     return "SHIFT_RIGHT";
    case LexTokenKind::LESS_EQUAL:                      return "LESS_EQUAL";
    case LexTokenKind::GREATER_EQUAL:                   return "GREATER_EQUAL";
    case LexTokenKind::EQUAL:                           return "EQUAL";
    case LexTokenKind::NOT_EQUAL:                       return "NOT_EQUAL";
    case LexTokenKind::LOGICAL_AND:                     return "LOGICAL_AND";
    case LexTokenKind::LOGICAL_OR:                      return "LOGICAL_OR";
    case LexTokenKind::LOGICAL_XOR:                     return "LOGICAL_XOR";
    case LexTokenKind::ADD_ASSIGN:                      return "ADD_ASSIGN";
    case LexTokenKind::SUBTRACT_ASSIGN:                 return "SUBTRACT_ASSIGN";
    case LexTokenKind::MULTIPLY_ASSIGN:                 return "MULTIPLY_ASSIGN";
    case LexTokenKind::DIVIDE_ASSIGN:                   return "DIVIDE_ASSIGN";
    case LexTokenKind::MODULO_ASSIGN:                   return "MODULO_ASSIGN";
    case LexTokenKind::AND_ASSIGN:                      return "AND_ASSIGN";
    case LexTokenKind::OR_ASSIGN:                       return "OR_ASSIGN";
    case LexTokenKind::XOR_ASSIGN:                      return "XOR_ASSIGN";
    case LexTokenKind::SHIFT_LEFT_ASSIGN:               return "SHIFT_LEFT_ASSIGN";
    case LexTokenKind::SHIFT_RIGHT_ASSIGN:              return "SHIFT_RIGHT_ASSIGN";
    case LexTokenKind::KW_EXPLICIT_INTERP_AMD:          return "KW_EXPLICIT_INTERP_AMD";
    case LexTokenKind::KW_FUNCTION:                     return "KW_FUNCTION";
    case LexTokenKind::KW_SAMPLER_EXTERNAL2_DY2_YEXT:   return "KW_SAMPLER_EXTERNAL2_DY2_YEXT";
    case LexTokenKind::KW_ACCELERATION_STRUCTURE_EXT:   return "KW_ACCELERATION_STRUCTURE_EXT";
    case LexTokenKind::KW_ACCELERATION_STRUCTURE_NV:    return "KW_ACCELERATION_STRUCTURE_NV";
    case LexTokenKind::KW_ATOMIC_UINT:                  return "KW_ATOMIC_UINT";
    case LexTokenKind::KW_ATTACHMENT_EXT:               return "KW_ATTACHMENT_EXT";
    case LexTokenKind::KW_ATTRIBUTE:                    return "KW_ATTRIBUTE";
    case LexTokenKind::KW_BF16VEC2:                     return "KW_BF16VEC2";
    case LexTokenKind::KW_BF16VEC3:                     return "KW_BF16VEC3";
    case LexTokenKind::KW_BF16VEC4:                     return "KW_BF16VEC4";
    case LexTokenKind::KW_BFLOAT16_T:                   return "KW_BFLOAT16_T";
    case LexTokenKind::KW_BOOL:                         return "KW_BOOL";
    case LexTokenKind::KW_BREAK:                        return "KW_BREAK";
    case LexTokenKind::KW_BUFFER:                       return "KW_BUFFER";
    case LexTokenKind::KW_BVEC_2:                       return "KW_BVEC_2";
    case LexTokenKind::KW_BVEC_3:                       return "KW_BVEC_3";
    case LexTokenKind::KW_BVEC_4:                       return "KW_BVEC_4";
    case LexTokenKind::KW_CALLABLE_DATA_EXT:            return "KW_CALLABLE_DATA_EXT";
    case LexTokenKind::KW_CALLABLE_DATA_IN_EXT:         return "KW_CALLABLE_DATA_IN_EXT";
    case LexTokenKind::KW_CALLABLE_DATA_IN_NV:          return "KW_CALLABLE_DATA_IN_NV";
    case LexTokenKind::KW_CALLABLE_DATA_NV:             return "KW_CALLABLE_DATA_NV";
    case LexTokenKind::KW_CASE:                         return "KW_CASE";
    case LexTokenKind::KW_CENTROID:                     return "KW_CENTROID";
    case LexTokenKind::KW_COHERENT:                     return "KW_COHERENT";
    case LexTokenKind::KW_CONST:                        return "KW_CONST";
    case LexTokenKind::KW_CONTINUE:                     return "KW_CONTINUE";
    case LexTokenKind::KW_COOPMAT:                      return "KW_COOPMAT";
    case LexTokenKind::KW_COOPVEC_NV:                   return "KW_COOPVEC_NV";
    case LexTokenKind::KW_DEFAULT:                      return "KW_DEFAULT";
    case LexTokenKind::KW_DEMOTE:                       return "KW_DEMOTE";
    case LexTokenKind::KW_DEVICECOHERENT:               return "KW_DEVICECOHERENT";
    case LexTokenKind::KW_DISCARD:                      return "KW_DISCARD";
    case LexTokenKind::KW_DMAT_2:                       return "KW_DMAT_2";
    case LexTokenKind::KW_DMAT_2X_2:                    return "KW_DMAT_2X_2";
    case LexTokenKind::KW_DMAT_2X_3:                    return "KW_DMAT_2X_3";
    case LexTokenKind::KW_DMAT_2X_4:                    return "KW_DMAT_2X_4";
    case LexTokenKind::KW_DMAT_3:                       return "KW_DMAT_3";
    case LexTokenKind::KW_DMAT_3X_2:                    return "KW_DMAT_3X_2";
    case LexTokenKind::KW_DMAT_3X_3:                    return "KW_DMAT_3X_3";
    case LexTokenKind::KW_DMAT_3X_4:                    return "KW_DMAT_3X_4";
    case LexTokenKind::KW_DMAT_4:                       return "KW_DMAT_4";
    case LexTokenKind::KW_DMAT_4X_2:                    return "KW_DMAT_4X_2";
    case LexTokenKind::KW_DMAT_4X_3:                    return "KW_DMAT_4X_3";
    case LexTokenKind::KW_DMAT_4X_4:                    return "KW_DMAT_4X_4";
    case LexTokenKind::KW_DO:                           return "KW_DO";
    case LexTokenKind::KW_DOUBLE:                       return "KW_DOUBLE";
    case LexTokenKind::KW_DVEC_2:                       return "KW_DVEC_2";
    case LexTokenKind::KW_DVEC_3:                       return "KW_DVEC_3";
    case LexTokenKind::KW_DVEC_4:                       return "KW_DVEC_4";
    case LexTokenKind::KW_ELSE:                         return "KW_ELSE";
    case LexTokenKind::KW_F16IMAGE1_D:                  return "KW_F16IMAGE1_D";
    case LexTokenKind::KW_F16IMAGE1_D_ARRAY:            return "KW_F16IMAGE1_D_ARRAY";
    case LexTokenKind::KW_F16IMAGE2_D:                  return "KW_F16IMAGE2_D";
    case LexTokenKind::KW_F16IMAGE2_D_ARRAY:            return "KW_F16IMAGE2_D_ARRAY";
    case LexTokenKind::KW_F16IMAGE2_DMS:                return "KW_F16IMAGE2_DMS";
    case LexTokenKind::KW_F16IMAGE2_DMS_ARRAY:          return "KW_F16IMAGE2_DMS_ARRAY";
    case LexTokenKind::KW_F16IMAGE2_D_RECT:             return "KW_F16IMAGE2_D_RECT";
    case LexTokenKind::KW_F16IMAGE3_D:                  return "KW_F16IMAGE3_D";
    case LexTokenKind::KW_F16IMAGE_BUFFER:              return "KW_F16IMAGE_BUFFER";
    case LexTokenKind::KW_F16IMAGE_CUBE:                return "KW_F16IMAGE_CUBE";
    case LexTokenKind::KW_F16IMAGE_CUBE_ARRAY:          return "KW_F16IMAGE_CUBE_ARRAY";
    case LexTokenKind::KW_F16MAT2:                      return "KW_F16MAT2";
    case LexTokenKind::KW_F16MAT2X2:                    return "KW_F16MAT2X2";
    case LexTokenKind::KW_F16MAT2X3:                    return "KW_F16MAT2X3";
    case LexTokenKind::KW_F16MAT2X4:                    return "KW_F16MAT2X4";
    case LexTokenKind::KW_F16MAT3:                      return "KW_F16MAT3";
    case LexTokenKind::KW_F16MAT3X2:                    return "KW_F16MAT3X2";
    case LexTokenKind::KW_F16MAT3X3:                    return "KW_F16MAT3X3";
    case LexTokenKind::KW_F16MAT3X4:                    return "KW_F16MAT3X4";
    case LexTokenKind::KW_F16MAT4:                      return "KW_F16MAT4";
    case LexTokenKind::KW_F16MAT4X2:                    return "KW_F16MAT4X2";
    case LexTokenKind::KW_F16MAT4X3:                    return "KW_F16MAT4X3";
    case LexTokenKind::KW_F16MAT4X4:                    return "KW_F16MAT4X4";
    case LexTokenKind::KW_F16SAMPLER1_D:                return "KW_F16SAMPLER1_D";
    case LexTokenKind::KW_F16SAMPLER1_D_ARRAY:          return "KW_F16SAMPLER1_D_ARRAY";
    case LexTokenKind::KW_F16SAMPLER1_D_ARRAY_SHADOW:   return "KW_F16SAMPLER1_D_ARRAY_SHADOW";
    case LexTokenKind::KW_F16SAMPLER1_D_SHADOW:         return "KW_F16SAMPLER1_D_SHADOW";
    case LexTokenKind::KW_F16SAMPLER2_D:                return "KW_F16SAMPLER2_D";
    case LexTokenKind::KW_F16SAMPLER2_D_ARRAY:          return "KW_F16SAMPLER2_D_ARRAY";
    case LexTokenKind::KW_F16SAMPLER2_D_ARRAY_SHADOW:   return "KW_F16SAMPLER2_D_ARRAY_SHADOW";
    case LexTokenKind::KW_F16SAMPLER2_DMS:              return "KW_F16SAMPLER2_DMS";
    case LexTokenKind::KW_F16SAMPLER2_DMS_ARRAY:        return "KW_F16SAMPLER2_DMS_ARRAY";
    case LexTokenKind::KW_F16SAMPLER2_D_RECT:           return "KW_F16SAMPLER2_D_RECT";
    case LexTokenKind::KW_F16SAMPLER2_D_RECT_SHADOW:    return "KW_F16SAMPLER2_D_RECT_SHADOW";
    case LexTokenKind::KW_F16SAMPLER2_D_SHADOW:         return "KW_F16SAMPLER2_D_SHADOW";
    case LexTokenKind::KW_F16SAMPLER3_D:                return "KW_F16SAMPLER3_D";
    case LexTokenKind::KW_F16SAMPLER_BUFFER:            return "KW_F16SAMPLER_BUFFER";
    case LexTokenKind::KW_F16SAMPLER_CUBE:              return "KW_F16SAMPLER_CUBE";
    case LexTokenKind::KW_F16SAMPLER_CUBE_ARRAY:        return "KW_F16SAMPLER_CUBE_ARRAY";
    case LexTokenKind::KW_F16SAMPLER_CUBE_ARRAY_SHADOW: return "KW_F16SAMPLER_CUBE_ARRAY_SHADOW";
    case LexTokenKind::KW_F16SAMPLER_CUBE_SHADOW:       return "KW_F16SAMPLER_CUBE_SHADOW";
    case LexTokenKind::KW_F16SUBPASS_INPUT:             return "KW_F16SUBPASS_INPUT";
    case LexTokenKind::KW_F16SUBPASS_INPUT_MS:          return "KW_F16SUBPASS_INPUT_MS";
    case LexTokenKind::KW_F16TEXTURE1_D:                return "KW_F16TEXTURE1_D";
    case LexTokenKind::KW_F16TEXTURE1_D_ARRAY:          return "KW_F16TEXTURE1_D_ARRAY";
    case LexTokenKind::KW_F16TEXTURE2_D:                return "KW_F16TEXTURE2_D";
    case LexTokenKind::KW_F16TEXTURE2_D_ARRAY:          return "KW_F16TEXTURE2_D_ARRAY";
    case LexTokenKind::KW_F16TEXTURE2_DMS:              return "KW_F16TEXTURE2_DMS";
    case LexTokenKind::KW_F16TEXTURE2_DMS_ARRAY:        return "KW_F16TEXTURE2_DMS_ARRAY";
    case LexTokenKind::KW_F16TEXTURE2_D_RECT:           return "KW_F16TEXTURE2_D_RECT";
    case LexTokenKind::KW_F16TEXTURE3_D:                return "KW_F16TEXTURE3_D";
    case LexTokenKind::KW_F16TEXTURE_BUFFER:            return "KW_F16TEXTURE_BUFFER";
    case LexTokenKind::KW_F16TEXTURE_CUBE:              return "KW_F16TEXTURE_CUBE";
    case LexTokenKind::KW_F16TEXTURE_CUBE_ARRAY:        return "KW_F16TEXTURE_CUBE_ARRAY";
    case LexTokenKind::KW_F16VEC2:                      return "KW_F16VEC2";
    case LexTokenKind::KW_F16VEC3:                      return "KW_F16VEC3";
    case LexTokenKind::KW_F16VEC4:                      return "KW_F16VEC4";
    case LexTokenKind::KW_F32MAT2:                      return "KW_F32MAT2";
    case LexTokenKind::KW_F32MAT2X2:                    return "KW_F32MAT2X2";
    case LexTokenKind::KW_F32MAT2X3:                    return "KW_F32MAT2X3";
    case LexTokenKind::KW_F32MAT2X4:                    return "KW_F32MAT2X4";
    case LexTokenKind::KW_F32MAT3:                      return "KW_F32MAT3";
    case LexTokenKind::KW_F32MAT3X2:                    return "KW_F32MAT3X2";
    case LexTokenKind::KW_F32MAT3X3:                    return "KW_F32MAT3X3";
    case LexTokenKind::KW_F32MAT3X4:                    return "KW_F32MAT3X4";
    case LexTokenKind::KW_F32MAT4:                      return "KW_F32MAT4";
    case LexTokenKind::KW_F32MAT4X2:                    return "KW_F32MAT4X2";
    case LexTokenKind::KW_F32MAT4X3:                    return "KW_F32MAT4X3";
    case LexTokenKind::KW_F32MAT4X4:                    return "KW_F32MAT4X4";
    case LexTokenKind::KW_F32VEC2:                      return "KW_F32VEC2";
    case LexTokenKind::KW_F32VEC3:                      return "KW_F32VEC3";
    case LexTokenKind::KW_F32VEC4:                      return "KW_F32VEC4";
    case LexTokenKind::KW_F64MAT2:                      return "KW_F64MAT2";
    case LexTokenKind::KW_F64MAT2X2:                    return "KW_F64MAT2X2";
    case LexTokenKind::KW_F64MAT2X3:                    return "KW_F64MAT2X3";
    case LexTokenKind::KW_F64MAT2X4:                    return "KW_F64MAT2X4";
    case LexTokenKind::KW_F64MAT3:                      return "KW_F64MAT3";
    case LexTokenKind::KW_F64MAT3X2:                    return "KW_F64MAT3X2";
    case LexTokenKind::KW_F64MAT3X3:                    return "KW_F64MAT3X3";
    case LexTokenKind::KW_F64MAT3X4:                    return "KW_F64MAT3X4";
    case LexTokenKind::KW_F64MAT4:                      return "KW_F64MAT4";
    case LexTokenKind::KW_F64MAT4X2:                    return "KW_F64MAT4X2";
    case LexTokenKind::KW_F64MAT4X3:                    return "KW_F64MAT4X3";
    case LexTokenKind::KW_F64MAT4X4:                    return "KW_F64MAT4X4";
    case LexTokenKind::KW_F64VEC2:                      return "KW_F64VEC2";
    case LexTokenKind::KW_F64VEC3:                      return "KW_F64VEC3";
    case LexTokenKind::KW_F64VEC4:                      return "KW_F64VEC4";
    case LexTokenKind::KW_FCOOPMAT_NV:                  return "KW_FCOOPMAT_NV";
    case LexTokenKind::KW_FE4M3VEC2:                    return "KW_FE4M3VEC2";
    case LexTokenKind::KW_FE4M3VEC3:                    return "KW_FE4M3VEC3";
    case LexTokenKind::KW_FE4M3VEC4:                    return "KW_FE4M3VEC4";
    case LexTokenKind::KW_FE5M2VEC2:                    return "KW_FE5M2VEC2";
    case LexTokenKind::KW_FE5M2VEC3:                    return "KW_FE5M2VEC3";
    case LexTokenKind::KW_FE5M2VEC4:                    return "KW_FE5M2VEC4";
    case LexTokenKind::KW_FLAT:                         return "KW_FLAT";
    case LexTokenKind::KW_FLOAT:                        return "KW_FLOAT";
    case LexTokenKind::KW_FLOAT16_T:                    return "KW_FLOAT16_T";
    case LexTokenKind::KW_FLOAT32_T:                    return "KW_FLOAT32_T";
    case LexTokenKind::KW_FLOAT64_T:                    return "KW_FLOAT64_T";
    case LexTokenKind::KW_FLOATE4M3_T:                  return "KW_FLOATE4M3_T";
    case LexTokenKind::KW_FLOATE5M2_T:                  return "KW_FLOATE5M2_T";
    case LexTokenKind::KW_FOR:                          return "KW_FOR";
    case LexTokenKind::KW_HIGHP:                        return "KW_HIGHP";
    case LexTokenKind::KW_HIT_ATTRIBUTE_EXT:            return "KW_HIT_ATTRIBUTE_EXT";
    case LexTokenKind::KW_HIT_ATTRIBUTE_NV:             return "KW_HIT_ATTRIBUTE_NV";
    case LexTokenKind::KW_HIT_OBJECT_ATTRIBUTE_NV:      return "KW_HIT_OBJECT_ATTRIBUTE_NV";
    case LexTokenKind::KW_HIT_OBJECT_NV:                return "KW_HIT_OBJECT_NV";
    case LexTokenKind::KW_I16VEC2:                      return "KW_I16VEC2";
    case LexTokenKind::KW_I16VEC3:                      return "KW_I16VEC3";
    case LexTokenKind::KW_I16VEC4:                      return "KW_I16VEC4";
    case LexTokenKind::KW_I32VEC2:                      return "KW_I32VEC2";
    case LexTokenKind::KW_I32VEC3:                      return "KW_I32VEC3";
    case LexTokenKind::KW_I32VEC4:                      return "KW_I32VEC4";
    case LexTokenKind::KW_I64IMAGE1_D:                  return "KW_I64IMAGE1_D";
    case LexTokenKind::KW_I64IMAGE1_D_ARRAY:            return "KW_I64IMAGE1_D_ARRAY";
    case LexTokenKind::KW_I64IMAGE2_D:                  return "KW_I64IMAGE2_D";
    case LexTokenKind::KW_I64IMAGE2_D_ARRAY:            return "KW_I64IMAGE2_D_ARRAY";
    case LexTokenKind::KW_I64IMAGE2_DMS:                return "KW_I64IMAGE2_DMS";
    case LexTokenKind::KW_I64IMAGE2_DMS_ARRAY:          return "KW_I64IMAGE2_DMS_ARRAY";
    case LexTokenKind::KW_I64IMAGE2_D_RECT:             return "KW_I64IMAGE2_D_RECT";
    case LexTokenKind::KW_I64IMAGE3_D:                  return "KW_I64IMAGE3_D";
    case LexTokenKind::KW_I64IMAGE_BUFFER:              return "KW_I64IMAGE_BUFFER";
    case LexTokenKind::KW_I64IMAGE_CUBE:                return "KW_I64IMAGE_CUBE";
    case LexTokenKind::KW_I64IMAGE_CUBE_ARRAY:          return "KW_I64IMAGE_CUBE_ARRAY";
    case LexTokenKind::KW_I64VEC2:                      return "KW_I64VEC2";
    case LexTokenKind::KW_I64VEC3:                      return "KW_I64VEC3";
    case LexTokenKind::KW_I64VEC4:                      return "KW_I64VEC4";
    case LexTokenKind::KW_I8VEC2:                       return "KW_I8VEC2";
    case LexTokenKind::KW_I8VEC3:                       return "KW_I8VEC3";
    case LexTokenKind::KW_I8VEC4:                       return "KW_I8VEC4";
    case LexTokenKind::KW_IATTACHMENT_EXT:              return "KW_IATTACHMENT_EXT";
    case LexTokenKind::KW_ICOOPMAT_NV:                  return "KW_ICOOPMAT_NV";
    case LexTokenKind::KW_IF:                           return "KW_IF";
    case LexTokenKind::KW_IGNORE_INTERSECTION_EXT:      return "KW_IGNORE_INTERSECTION_EXT";
    case LexTokenKind::KW_IIMAGE_1_D:                   return "KW_IIMAGE_1_D";
    case LexTokenKind::KW_IIMAGE_1_D_ARRAY:             return "KW_IIMAGE_1_D_ARRAY";
    case LexTokenKind::KW_IIMAGE_2_D:                   return "KW_IIMAGE_2_D";
    case LexTokenKind::KW_IIMAGE_2_D_ARRAY:             return "KW_IIMAGE_2_D_ARRAY";
    case LexTokenKind::KW_IIMAGE_2_DMS:                 return "KW_IIMAGE_2_DMS";
    case LexTokenKind::KW_IIMAGE_2_DMS_ARRAY:           return "KW_IIMAGE_2_DMS_ARRAY";
    case LexTokenKind::KW_IIMAGE_2_D_RECT:              return "KW_IIMAGE_2_D_RECT";
    case LexTokenKind::KW_IIMAGE_3_D:                   return "KW_IIMAGE_3_D";
    case LexTokenKind::KW_IIMAGE_BUFFER:                return "KW_IIMAGE_BUFFER";
    case LexTokenKind::KW_IIMAGE_CUBE:                  return "KW_IIMAGE_CUBE";
    case LexTokenKind::KW_IIMAGE_CUBE_ARRAY:            return "KW_IIMAGE_CUBE_ARRAY";
    case LexTokenKind::KW_IMAGE_1_D:                    return "KW_IMAGE_1_D";
    case LexTokenKind::KW_IMAGE_1_D_ARRAY:              return "KW_IMAGE_1_D_ARRAY";
    case LexTokenKind::KW_IMAGE_2_D:                    return "KW_IMAGE_2_D";
    case LexTokenKind::KW_IMAGE_2_D_ARRAY:              return "KW_IMAGE_2_D_ARRAY";
    case LexTokenKind::KW_IMAGE_2_DMS:                  return "KW_IMAGE_2_DMS";
    case LexTokenKind::KW_IMAGE_2_DMS_ARRAY:            return "KW_IMAGE_2_DMS_ARRAY";
    case LexTokenKind::KW_IMAGE_2_D_RECT:               return "KW_IMAGE_2_D_RECT";
    case LexTokenKind::KW_IMAGE_3_D:                    return "KW_IMAGE_3_D";
    case LexTokenKind::KW_IMAGE_BUFFER:                 return "KW_IMAGE_BUFFER";
    case LexTokenKind::KW_IMAGE_CUBE:                   return "KW_IMAGE_CUBE";
    case LexTokenKind::KW_IMAGE_CUBE_ARRAY:             return "KW_IMAGE_CUBE_ARRAY";
    case LexTokenKind::KW_IN:                           return "KW_IN";
    case LexTokenKind::KW_INOUT:                        return "KW_INOUT";
    case LexTokenKind::KW_INT:                          return "KW_INT";
    case LexTokenKind::KW_INT16_T:                      return "KW_INT16_T";
    case LexTokenKind::KW_INT32_T:                      return "KW_INT32_T";
    case LexTokenKind::KW_INT64_T:                      return "KW_INT64_T";
    case LexTokenKind::KW_INT8_T:                       return "KW_INT8_T";
    case LexTokenKind::KW_INVARIANT:                    return "KW_INVARIANT";
    case LexTokenKind::KW_ISAMPLER_1_D:                 return "KW_ISAMPLER_1_D";
    case LexTokenKind::KW_ISAMPLER_1_D_ARRAY:           return "KW_ISAMPLER_1_D_ARRAY";
    case LexTokenKind::KW_ISAMPLER_2_D:                 return "KW_ISAMPLER_2_D";
    case LexTokenKind::KW_ISAMPLER_2_D_ARRAY:           return "KW_ISAMPLER_2_D_ARRAY";
    case LexTokenKind::KW_ISAMPLER_2_DMS:               return "KW_ISAMPLER_2_DMS";
    case LexTokenKind::KW_ISAMPLER_2_DMS_ARRAY:         return "KW_ISAMPLER_2_DMS_ARRAY";
    case LexTokenKind::KW_ISAMPLER_2_D_RECT:            return "KW_ISAMPLER_2_D_RECT";
    case LexTokenKind::KW_ISAMPLER_3_D:                 return "KW_ISAMPLER_3_D";
    case LexTokenKind::KW_ISAMPLER_BUFFER:              return "KW_ISAMPLER_BUFFER";
    case LexTokenKind::KW_ISAMPLER_CUBE:                return "KW_ISAMPLER_CUBE";
    case LexTokenKind::KW_ISAMPLER_CUBE_ARRAY:          return "KW_ISAMPLER_CUBE_ARRAY";
    case LexTokenKind::KW_ISUBPASS_INPUT:               return "KW_ISUBPASS_INPUT";
    case LexTokenKind::KW_ISUBPASS_INPUT_MS:            return "KW_ISUBPASS_INPUT_MS";
    case LexTokenKind::KW_ITEXTURE1_D:                  return "KW_ITEXTURE1_D";
    case LexTokenKind::KW_ITEXTURE1_D_ARRAY:            return "KW_ITEXTURE1_D_ARRAY";
    case LexTokenKind::KW_ITEXTURE2_D:                  return "KW_ITEXTURE2_D";
    case LexTokenKind::KW_ITEXTURE2_D_ARRAY:            return "KW_ITEXTURE2_D_ARRAY";
    case LexTokenKind::KW_ITEXTURE2_DMS:                return "KW_ITEXTURE2_DMS";
    case LexTokenKind::KW_ITEXTURE2_DMS_ARRAY:          return "KW_ITEXTURE2_DMS_ARRAY";
    case LexTokenKind::KW_ITEXTURE2_D_RECT:             return "KW_ITEXTURE2_D_RECT";
    case LexTokenKind::KW_ITEXTURE3_D:                  return "KW_ITEXTURE3_D";
    case LexTokenKind::KW_ITEXTURE_BUFFER:              return "KW_ITEXTURE_BUFFER";
    case LexTokenKind::KW_ITEXTURE_CUBE:                return "KW_ITEXTURE_CUBE";
    case LexTokenKind::KW_ITEXTURE_CUBE_ARRAY:          return "KW_ITEXTURE_CUBE_ARRAY";
    case LexTokenKind::KW_IVEC_2:                       return "KW_IVEC_2";
    case LexTokenKind::KW_IVEC_3:                       return "KW_IVEC_3";
    case LexTokenKind::KW_IVEC_4:                       return "KW_IVEC_4";
    case LexTokenKind::KW_LAYOUT:                       return "KW_LAYOUT";
    case LexTokenKind::KW_LOWP:                         return "KW_LOWP";
    case LexTokenKind::KW_MAT_2:                        return "KW_MAT_2";
    case LexTokenKind::KW_MAT_2X_2:                     return "KW_MAT_2X_2";
    case LexTokenKind::KW_MAT_2X_3:                     return "KW_MAT_2X_3";
    case LexTokenKind::KW_MAT_2X_4:                     return "KW_MAT_2X_4";
    case LexTokenKind::KW_MAT_3:                        return "KW_MAT_3";
    case LexTokenKind::KW_MAT_3X_2:                     return "KW_MAT_3X_2";
    case LexTokenKind::KW_MAT_3X_3:                     return "KW_MAT_3X_3";
    case LexTokenKind::KW_MAT_3X_4:                     return "KW_MAT_3X_4";
    case LexTokenKind::KW_MAT_4:                        return "KW_MAT_4";
    case LexTokenKind::KW_MAT_4X_2:                     return "KW_MAT_4X_2";
    case LexTokenKind::KW_MAT_4X_3:                     return "KW_MAT_4X_3";
    case LexTokenKind::KW_MAT_4X_4:                     return "KW_MAT_4X_4";
    case LexTokenKind::KW_MEDIUMP:                      return "KW_MEDIUMP";
    case LexTokenKind::KW_NONPRIVATE:                   return "KW_NONPRIVATE";
    case LexTokenKind::KW_NONTEMPORAL:                  return "KW_NONTEMPORAL";
    case LexTokenKind::KW_NONUNIFORM_EXT:               return "KW_NONUNIFORM_EXT";
    case LexTokenKind::KW_NOPERSPECTIVE:                return "KW_NOPERSPECTIVE";
    case LexTokenKind::KW_OUT:                          return "KW_OUT";
    case LexTokenKind::KW_PACKED:                       return "KW_PACKED";
    case LexTokenKind::KW_PATCH:                        return "KW_PATCH";
    case LexTokenKind::KW_PERPRIMITIVE_EXT:             return "KW_PERPRIMITIVE_EXT";
    case LexTokenKind::KW_PERPRIMITIVE_NV:              return "KW_PERPRIMITIVE_NV";
    case LexTokenKind::KW_PERVERTEX_EXT:                return "KW_PERVERTEX_EXT";
    case LexTokenKind::KW_PERVERTEX_NV:                 return "KW_PERVERTEX_NV";
    case LexTokenKind::KW_PERVIEW_NV:                   return "KW_PERVIEW_NV";
    case LexTokenKind::KW_PRECISE:                      return "KW_PRECISE";
    case LexTokenKind::KW_PRECISION:                    return "KW_PRECISION";
    case LexTokenKind::KW_QUEUEFAMILYCOHERENT:          return "KW_QUEUEFAMILYCOHERENT";
    case LexTokenKind::KW_RAY_PAYLOAD_EXT:              return "KW_RAY_PAYLOAD_EXT";
    case LexTokenKind::KW_RAY_PAYLOAD_IN_EXT:           return "KW_RAY_PAYLOAD_IN_EXT";
    case LexTokenKind::KW_RAY_PAYLOAD_IN_NV:            return "KW_RAY_PAYLOAD_IN_NV";
    case LexTokenKind::KW_RAY_PAYLOAD_NV:               return "KW_RAY_PAYLOAD_NV";
    case LexTokenKind::KW_RAY_QUERY_EXT:                return "KW_RAY_QUERY_EXT";
    case LexTokenKind::KW_READONLY:                     return "KW_READONLY";
    case LexTokenKind::KW_RESOURCE:                     return "KW_RESOURCE";
    case LexTokenKind::KW_RESTRICT:                     return "KW_RESTRICT";
    case LexTokenKind::KW_RETURN:                       return "KW_RETURN";
    case LexTokenKind::KW_SAMPLE:                       return "KW_SAMPLE";
    case LexTokenKind::KW_SAMPLER:                      return "KW_SAMPLER";
    case LexTokenKind::KW_SAMPLER_1_D:                  return "KW_SAMPLER_1_D";
    case LexTokenKind::KW_SAMPLER_1_D_ARRAY:            return "KW_SAMPLER_1_D_ARRAY";
    case LexTokenKind::KW_SAMPLER_1_D_ARRAY_SHADOW:     return "KW_SAMPLER_1_D_ARRAY_SHADOW";
    case LexTokenKind::KW_SAMPLER_1_D_SHADOW:           return "KW_SAMPLER_1_D_SHADOW";
    case LexTokenKind::KW_SAMPLER_2_D:                  return "KW_SAMPLER_2_D";
    case LexTokenKind::KW_SAMPLER_2_D_ARRAY:            return "KW_SAMPLER_2_D_ARRAY";
    case LexTokenKind::KW_SAMPLER_2_D_ARRAY_SHADOW:     return "KW_SAMPLER_2_D_ARRAY_SHADOW";
    case LexTokenKind::KW_SAMPLER_2_DMS:                return "KW_SAMPLER_2_DMS";
    case LexTokenKind::KW_SAMPLER_2_DMS_ARRAY:          return "KW_SAMPLER_2_DMS_ARRAY";
    case LexTokenKind::KW_SAMPLER_2_D_RECT:             return "KW_SAMPLER_2_D_RECT";
    case LexTokenKind::KW_SAMPLER_2_D_RECT_SHADOW:      return "KW_SAMPLER_2_D_RECT_SHADOW";
    case LexTokenKind::KW_SAMPLER_2_D_SHADOW:           return "KW_SAMPLER_2_D_SHADOW";
    case LexTokenKind::KW_SAMPLER_3_D:                  return "KW_SAMPLER_3_D";
    case LexTokenKind::KW_SAMPLER_BUFFER:               return "KW_SAMPLER_BUFFER";
    case LexTokenKind::KW_SAMPLER_CUBE:                 return "KW_SAMPLER_CUBE";
    case LexTokenKind::KW_SAMPLER_CUBE_ARRAY:           return "KW_SAMPLER_CUBE_ARRAY";
    case LexTokenKind::KW_SAMPLER_CUBE_ARRAY_SHADOW:    return "KW_SAMPLER_CUBE_ARRAY_SHADOW";
    case LexTokenKind::KW_SAMPLER_CUBE_SHADOW:          return "KW_SAMPLER_CUBE_SHADOW";
    case LexTokenKind::KW_SAMPLER_EXTERNAL_OES:         return "KW_SAMPLER_EXTERNAL_OES";
    case LexTokenKind::KW_SAMPLER_SHADOW:               return "KW_SAMPLER_SHADOW";
    case LexTokenKind::KW_SHADERCALLCOHERENT:           return "KW_SHADERCALLCOHERENT";
    case LexTokenKind::KW_SHARED:                       return "KW_SHARED";
    case LexTokenKind::KW_SMOOTH:                       return "KW_SMOOTH";
    case LexTokenKind::KW_SPIRV_BY_REFERENCE:           return "KW_SPIRV_BY_REFERENCE";
    case LexTokenKind::KW_SPIRV_DECORATE:               return "KW_SPIRV_DECORATE";
    case LexTokenKind::KW_SPIRV_DECORATE_ID:            return "KW_SPIRV_DECORATE_ID";
    case LexTokenKind::KW_SPIRV_DECORATE_STRING:        return "KW_SPIRV_DECORATE_STRING";
    case LexTokenKind::KW_SPIRV_EXECUTION_MODE:         return "KW_SPIRV_EXECUTION_MODE";
    case LexTokenKind::KW_SPIRV_EXECUTION_MODE_ID:      return "KW_SPIRV_EXECUTION_MODE_ID";
    case LexTokenKind::KW_SPIRV_INSTRUCTION:            return "KW_SPIRV_INSTRUCTION";
    case LexTokenKind::KW_SPIRV_LITERAL:                return "KW_SPIRV_LITERAL";
    case LexTokenKind::KW_SPIRV_STORAGE_CLASS:          return "KW_SPIRV_STORAGE_CLASS";
    case LexTokenKind::KW_SPIRV_TYPE:                   return "KW_SPIRV_TYPE";
    case LexTokenKind::KW_STRUCT:                       return "KW_STRUCT";
    case LexTokenKind::KW_SUBGROUPCOHERENT:             return "KW_SUBGROUPCOHERENT";
    case LexTokenKind::KW_SUBPASS_INPUT:                return "KW_SUBPASS_INPUT";
    case LexTokenKind::KW_SUBPASS_INPUT_MS:             return "KW_SUBPASS_INPUT_MS";
    case LexTokenKind::KW_SUBROUTINE:                   return "KW_SUBROUTINE";
    case LexTokenKind::KW_SUPERP:                       return "KW_SUPERP";
    case LexTokenKind::KW_SWITCH:                       return "KW_SWITCH";
    case LexTokenKind::KW_TASK_NV:                      return "KW_TASK_NV";
    case LexTokenKind::KW_TASK_PAYLOAD_SHARED_EXT:      return "KW_TASK_PAYLOAD_SHARED_EXT";
    case LexTokenKind::KW_TENSOR_ARM:                   return "KW_TENSOR_ARM";
    case LexTokenKind::KW_TENSOR_LAYOUT_NV:             return "KW_TENSOR_LAYOUT_NV";
    case LexTokenKind::KW_TENSOR_VIEW_NV:               return "KW_TENSOR_VIEW_NV";
    case LexTokenKind::KW_TERMINATE_INVOCATION:         return "KW_TERMINATE_INVOCATION";
    case LexTokenKind::KW_TERMINATE_RAY_EXT:            return "KW_TERMINATE_RAY_EXT";
    case LexTokenKind::KW_TEXTURE1_D:                   return "KW_TEXTURE1_D";
    case LexTokenKind::KW_TEXTURE1_D_ARRAY:             return "KW_TEXTURE1_D_ARRAY";
    case LexTokenKind::KW_TEXTURE2_D:                   return "KW_TEXTURE2_D";
    case LexTokenKind::KW_TEXTURE2_D_ARRAY:             return "KW_TEXTURE2_D_ARRAY";
    case LexTokenKind::KW_TEXTURE2_DMS:                 return "KW_TEXTURE2_DMS";
    case LexTokenKind::KW_TEXTURE2_DMS_ARRAY:           return "KW_TEXTURE2_DMS_ARRAY";
    case LexTokenKind::KW_TEXTURE2_D_RECT:              return "KW_TEXTURE2_D_RECT";
    case LexTokenKind::KW_TEXTURE3_D:                   return "KW_TEXTURE3_D";
    case LexTokenKind::KW_TEXTURE_BUFFER:               return "KW_TEXTURE_BUFFER";
    case LexTokenKind::KW_TEXTURE_CUBE:                 return "KW_TEXTURE_CUBE";
    case LexTokenKind::KW_TEXTURE_CUBE_ARRAY:           return "KW_TEXTURE_CUBE_ARRAY";
    case LexTokenKind::KW_TILE_IMAGE_EXT:               return "KW_TILE_IMAGE_EXT";
    case LexTokenKind::KW_U16VEC2:                      return "KW_U16VEC2";
    case LexTokenKind::KW_U16VEC3:                      return "KW_U16VEC3";
    case LexTokenKind::KW_U16VEC4:                      return "KW_U16VEC4";
    case LexTokenKind::KW_U32VEC2:                      return "KW_U32VEC2";
    case LexTokenKind::KW_U32VEC3:                      return "KW_U32VEC3";
    case LexTokenKind::KW_U32VEC4:                      return "KW_U32VEC4";
    case LexTokenKind::KW_U64IMAGE1_D:                  return "KW_U64IMAGE1_D";
    case LexTokenKind::KW_U64IMAGE1_D_ARRAY:            return "KW_U64IMAGE1_D_ARRAY";
    case LexTokenKind::KW_U64IMAGE2_D:                  return "KW_U64IMAGE2_D";
    case LexTokenKind::KW_U64IMAGE2_D_ARRAY:            return "KW_U64IMAGE2_D_ARRAY";
    case LexTokenKind::KW_U64IMAGE2_DMS:                return "KW_U64IMAGE2_DMS";
    case LexTokenKind::KW_U64IMAGE2_DMS_ARRAY:          return "KW_U64IMAGE2_DMS_ARRAY";
    case LexTokenKind::KW_U64IMAGE2_D_RECT:             return "KW_U64IMAGE2_D_RECT";
    case LexTokenKind::KW_U64IMAGE3_D:                  return "KW_U64IMAGE3_D";
    case LexTokenKind::KW_U64IMAGE_BUFFER:              return "KW_U64IMAGE_BUFFER";
    case LexTokenKind::KW_U64IMAGE_CUBE:                return "KW_U64IMAGE_CUBE";
    case LexTokenKind::KW_U64IMAGE_CUBE_ARRAY:          return "KW_U64IMAGE_CUBE_ARRAY";
    case LexTokenKind::KW_U64VEC2:                      return "KW_U64VEC2";
    case LexTokenKind::KW_U64VEC3:                      return "KW_U64VEC3";
    case LexTokenKind::KW_U64VEC4:                      return "KW_U64VEC4";
    case LexTokenKind::KW_U8VEC2:                       return "KW_U8VEC2";
    case LexTokenKind::KW_U8VEC3:                       return "KW_U8VEC3";
    case LexTokenKind::KW_U8VEC4:                       return "KW_U8VEC4";
    case LexTokenKind::KW_UATTACHMENT_EXT:              return "KW_UATTACHMENT_EXT";
    case LexTokenKind::KW_UCOOPMAT_NV:                  return "KW_UCOOPMAT_NV";
    case LexTokenKind::KW_UIMAGE_1_D:                   return "KW_UIMAGE_1_D";
    case LexTokenKind::KW_UIMAGE_1_D_ARRAY:             return "KW_UIMAGE_1_D_ARRAY";
    case LexTokenKind::KW_UIMAGE_2_D:                   return "KW_UIMAGE_2_D";
    case LexTokenKind::KW_UIMAGE_2_D_ARRAY:             return "KW_UIMAGE_2_D_ARRAY";
    case LexTokenKind::KW_UIMAGE_2_DMS:                 return "KW_UIMAGE_2_DMS";
    case LexTokenKind::KW_UIMAGE_2_DMS_ARRAY:           return "KW_UIMAGE_2_DMS_ARRAY";
    case LexTokenKind::KW_UIMAGE_2_D_RECT:              return "KW_UIMAGE_2_D_RECT";
    case LexTokenKind::KW_UIMAGE_3_D:                   return "KW_UIMAGE_3_D";
    case LexTokenKind::KW_UIMAGE_BUFFER:                return "KW_UIMAGE_BUFFER";
    case LexTokenKind::KW_UIMAGE_CUBE:                  return "KW_UIMAGE_CUBE";
    case LexTokenKind::KW_UIMAGE_CUBE_ARRAY:            return "KW_UIMAGE_CUBE_ARRAY";
    case LexTokenKind::KW_UINT:                         return "KW_UINT";
    case LexTokenKind::KW_UINT16_T:                     return "KW_UINT16_T";
    case LexTokenKind::KW_UINT32_T:                     return "KW_UINT32_T";
    case LexTokenKind::KW_UINT64_T:                     return "KW_UINT64_T";
    case LexTokenKind::KW_UINT8_T:                      return "KW_UINT8_T";
    case LexTokenKind::KW_UNIFORM:                      return "KW_UNIFORM";
    case LexTokenKind::KW_USAMPLER_1_D:                 return "KW_USAMPLER_1_D";
    case LexTokenKind::KW_USAMPLER_1_D_ARRAY:           return "KW_USAMPLER_1_D_ARRAY";
    case LexTokenKind::KW_USAMPLER_2_D:                 return "KW_USAMPLER_2_D";
    case LexTokenKind::KW_USAMPLER_2_D_ARRAY:           return "KW_USAMPLER_2_D_ARRAY";
    case LexTokenKind::KW_USAMPLER_2_DMS:               return "KW_USAMPLER_2_DMS";
    case LexTokenKind::KW_USAMPLER_2_DMS_ARRAY:         return "KW_USAMPLER_2_DMS_ARRAY";
    case LexTokenKind::KW_USAMPLER_2_D_RECT:            return "KW_USAMPLER_2_D_RECT";
    case LexTokenKind::KW_USAMPLER_3_D:                 return "KW_USAMPLER_3_D";
    case LexTokenKind::KW_USAMPLER_BUFFER:              return "KW_USAMPLER_BUFFER";
    case LexTokenKind::KW_USAMPLER_CUBE:                return "KW_USAMPLER_CUBE";
    case LexTokenKind::KW_USAMPLER_CUBE_ARRAY:          return "KW_USAMPLER_CUBE_ARRAY";
    case LexTokenKind::KW_USUBPASS_INPUT:               return "KW_USUBPASS_INPUT";
    case LexTokenKind::KW_USUBPASS_INPUT_MS:            return "KW_USUBPASS_INPUT_MS";
    case LexTokenKind::KW_UTEXTURE1_D:                  return "KW_UTEXTURE1_D";
    case LexTokenKind::KW_UTEXTURE1_D_ARRAY:            return "KW_UTEXTURE1_D_ARRAY";
    case LexTokenKind::KW_UTEXTURE2_D:                  return "KW_UTEXTURE2_D";
    case LexTokenKind::KW_UTEXTURE2_D_ARRAY:            return "KW_UTEXTURE2_D_ARRAY";
    case LexTokenKind::KW_UTEXTURE2_DMS:                return "KW_UTEXTURE2_DMS";
    case LexTokenKind::KW_UTEXTURE2_DMS_ARRAY:          return "KW_UTEXTURE2_DMS_ARRAY";
    case LexTokenKind::KW_UTEXTURE2_D_RECT:             return "KW_UTEXTURE2_D_RECT";
    case LexTokenKind::KW_UTEXTURE3_D:                  return "KW_UTEXTURE3_D";
    case LexTokenKind::KW_UTEXTURE_BUFFER:              return "KW_UTEXTURE_BUFFER";
    case LexTokenKind::KW_UTEXTURE_CUBE:                return "KW_UTEXTURE_CUBE";
    case LexTokenKind::KW_UTEXTURE_CUBE_ARRAY:          return "KW_UTEXTURE_CUBE_ARRAY";
    case LexTokenKind::KW_UVEC_2:                       return "KW_UVEC_2";
    case LexTokenKind::KW_UVEC_3:                       return "KW_UVEC_3";
    case LexTokenKind::KW_UVEC_4:                       return "KW_UVEC_4";
    case LexTokenKind::KW_VARYING:                      return "KW_VARYING";
    case LexTokenKind::KW_VEC_2:                        return "KW_VEC_2";
    case LexTokenKind::KW_VEC_3:                        return "KW_VEC_3";
    case LexTokenKind::KW_VEC_4:                        return "KW_VEC_4";
    case LexTokenKind::KW_VOID:                         return "KW_VOID";
    case LexTokenKind::KW_VOLATILE:                     return "KW_VOLATILE";
    case LexTokenKind::KW_WHILE:                        return "KW_WHILE";
    case LexTokenKind::KW_WORKGROUPCOHERENT:            return "KW_WORKGROUPCOHERENT";
    case LexTokenKind::KW_WRITEONLY:                    return "KW_WRITEONLY";
    case LexTokenKind::ERROR_INVALID_CHARACTER:         return "ERROR_INVALID_CHARACTER";
    case LexTokenKind::ERROR_UNSUPPORTED_OPERATOR:      return "ERROR_UNSUPPORTED_OPERATOR";
    case LexTokenKind::ERROR_NUL_CHARACTER:             return "ERROR_NUL_CHARACTER";
    case LexTokenKind::ERROR_INVALID_NUMBER:            return "ERROR_INVALID_NUMBER";
    case LexTokenKind::ERROR_UNSUPPORTED_LITERAL:       return "ERROR_UNSUPPORTED_LITERAL";
    case LexTokenKind::ERROR_UNTERMINATED_COMMENT:      return "ERROR_UNTERMINATED_COMMENT";
    case LexTokenKind::ERROR_INVALID_COMMENT:           return "ERROR_INVALID_COMMENT";
    case LexTokenKind::ERROR_STRING_LITERAL:            return "ERROR_STRING_LITERAL";
    case LexTokenKind::ERROR_INVALID_STRING:            return "ERROR_INVALID_STRING";
    case LexTokenKind::ERROR_UNTERMINATED_STRING:       return "ERROR_UNTERMINATED_STRING";
    case LexTokenKind::ERROR_IDENTIFIER_TOO_LONG:       return "ERROR_IDENTIFIER_TOO_LONG";
    case LexTokenKind::ERROR_PREPROCESSOR_DIRECTIVE:    return "ERROR_PREPROCESSOR_DIRECTIVE";
    case LexTokenKind::ERROR_INVALID_OPTIONS:           return "ERROR_INVALID_OPTIONS";
    case LexTokenKind::ERROR_SOURCE_TOO_LARGE:          return "ERROR_SOURCE_TOO_LARGE";
    }

    return "INVALID_TOKEN_KIND";
}

/**
 * @brief Classifies a concrete kind without storing another field.
 * @param kind Concrete token kind.
 * @return Broad category; unknown values are errors.
 */
LexTokenCategory LexCategory(LexTokenKind kind) noexcept {
    switch (kind) {
    case LexTokenKind::END_OF_INPUT:                    return LexTokenCategory::END;
    case LexTokenKind::IDENTIFIER:                      return LexTokenCategory::IDENTIFIER;
    case LexTokenKind::RESERVED_WORD:                   return LexTokenCategory::RESERVED;
    case LexTokenKind::BOOLEAN_TRUE:
    case LexTokenKind::BOOLEAN_FALSE:                   return LexTokenCategory::BOOLEAN_LITERAL;
    case LexTokenKind::INTEGER_LITERAL:
    case LexTokenKind::UNSIGNED_INTEGER_LITERAL:
    case LexTokenKind::INTEGER_16_LITERAL:
    case LexTokenKind::UNSIGNED_INTEGER_16_LITERAL:
    case LexTokenKind::INTEGER_64_LITERAL:
    case LexTokenKind::UNSIGNED_INTEGER_64_LITERAL:     return LexTokenCategory::INTEGER_LITERAL;
    case LexTokenKind::FLOAT_LITERAL:
    case LexTokenKind::DOUBLE_LITERAL:
    case LexTokenKind::FLOAT_16_LITERAL:                return LexTokenCategory::FLOAT_LITERAL;
    case LexTokenKind::STRING_LITERAL:                  return LexTokenCategory::STRING_LITERAL;
    case LexTokenKind::WHITESPACE:
    case LexTokenKind::LINE_COMMENT:
    case LexTokenKind::BLOCK_COMMENT:
    case LexTokenKind::LINE_CONTINUATION:               return LexTokenCategory::TRIVIA;
    case LexTokenKind::PREPROCESSOR_DIRECTIVE:          return LexTokenCategory::PREPROCESSOR;
    case LexTokenKind::LEFT_PAREN:
    case LexTokenKind::RIGHT_PAREN:
    case LexTokenKind::LEFT_BRACKET:
    case LexTokenKind::RIGHT_BRACKET:
    case LexTokenKind::LEFT_BRACE:
    case LexTokenKind::RIGHT_BRACE:
    case LexTokenKind::SEMICOLON:
    case LexTokenKind::COMMA:
    case LexTokenKind::DOT:
    case LexTokenKind::COLON:
    case LexTokenKind::QUESTION:                        return LexTokenCategory::PUNCTUATION;
    case LexTokenKind::PLUS:
    case LexTokenKind::MINUS:
    case LexTokenKind::STAR:
    case LexTokenKind::SLASH:
    case LexTokenKind::PERCENT:
    case LexTokenKind::BITWISE_NOT:
    case LexTokenKind::LOGICAL_NOT:
    case LexTokenKind::BITWISE_AND:
    case LexTokenKind::BITWISE_OR:
    case LexTokenKind::BITWISE_XOR:
    case LexTokenKind::ASSIGN:
    case LexTokenKind::LESS:
    case LexTokenKind::GREATER:
    case LexTokenKind::INCREMENT:
    case LexTokenKind::DECREMENT:
    case LexTokenKind::SHIFT_LEFT:
    case LexTokenKind::SHIFT_RIGHT:
    case LexTokenKind::LESS_EQUAL:
    case LexTokenKind::GREATER_EQUAL:
    case LexTokenKind::EQUAL:
    case LexTokenKind::NOT_EQUAL:
    case LexTokenKind::LOGICAL_AND:
    case LexTokenKind::LOGICAL_OR:
    case LexTokenKind::LOGICAL_XOR:
    case LexTokenKind::ADD_ASSIGN:
    case LexTokenKind::SUBTRACT_ASSIGN:
    case LexTokenKind::MULTIPLY_ASSIGN:
    case LexTokenKind::DIVIDE_ASSIGN:
    case LexTokenKind::MODULO_ASSIGN:
    case LexTokenKind::AND_ASSIGN:
    case LexTokenKind::OR_ASSIGN:
    case LexTokenKind::XOR_ASSIGN:
    case LexTokenKind::SHIFT_LEFT_ASSIGN:
    case LexTokenKind::SHIFT_RIGHT_ASSIGN:              return LexTokenCategory::OPERATOR;
    case LexTokenKind::KW_EXPLICIT_INTERP_AMD:
    case LexTokenKind::KW_FUNCTION:
    case LexTokenKind::KW_SAMPLER_EXTERNAL2_DY2_YEXT:
    case LexTokenKind::KW_ACCELERATION_STRUCTURE_EXT:
    case LexTokenKind::KW_ACCELERATION_STRUCTURE_NV:
    case LexTokenKind::KW_ATOMIC_UINT:
    case LexTokenKind::KW_ATTACHMENT_EXT:
    case LexTokenKind::KW_ATTRIBUTE:
    case LexTokenKind::KW_BF16VEC2:
    case LexTokenKind::KW_BF16VEC3:
    case LexTokenKind::KW_BF16VEC4:
    case LexTokenKind::KW_BFLOAT16_T:
    case LexTokenKind::KW_BOOL:
    case LexTokenKind::KW_BREAK:
    case LexTokenKind::KW_BUFFER:
    case LexTokenKind::KW_BVEC_2:
    case LexTokenKind::KW_BVEC_3:
    case LexTokenKind::KW_BVEC_4:
    case LexTokenKind::KW_CALLABLE_DATA_EXT:
    case LexTokenKind::KW_CALLABLE_DATA_IN_EXT:
    case LexTokenKind::KW_CALLABLE_DATA_IN_NV:
    case LexTokenKind::KW_CALLABLE_DATA_NV:
    case LexTokenKind::KW_CASE:
    case LexTokenKind::KW_CENTROID:
    case LexTokenKind::KW_COHERENT:
    case LexTokenKind::KW_CONST:
    case LexTokenKind::KW_CONTINUE:
    case LexTokenKind::KW_COOPMAT:
    case LexTokenKind::KW_COOPVEC_NV:
    case LexTokenKind::KW_DEFAULT:
    case LexTokenKind::KW_DEMOTE:
    case LexTokenKind::KW_DEVICECOHERENT:
    case LexTokenKind::KW_DISCARD:
    case LexTokenKind::KW_DMAT_2:
    case LexTokenKind::KW_DMAT_2X_2:
    case LexTokenKind::KW_DMAT_2X_3:
    case LexTokenKind::KW_DMAT_2X_4:
    case LexTokenKind::KW_DMAT_3:
    case LexTokenKind::KW_DMAT_3X_2:
    case LexTokenKind::KW_DMAT_3X_3:
    case LexTokenKind::KW_DMAT_3X_4:
    case LexTokenKind::KW_DMAT_4:
    case LexTokenKind::KW_DMAT_4X_2:
    case LexTokenKind::KW_DMAT_4X_3:
    case LexTokenKind::KW_DMAT_4X_4:
    case LexTokenKind::KW_DO:
    case LexTokenKind::KW_DOUBLE:
    case LexTokenKind::KW_DVEC_2:
    case LexTokenKind::KW_DVEC_3:
    case LexTokenKind::KW_DVEC_4:
    case LexTokenKind::KW_ELSE:
    case LexTokenKind::KW_F16IMAGE1_D:
    case LexTokenKind::KW_F16IMAGE1_D_ARRAY:
    case LexTokenKind::KW_F16IMAGE2_D:
    case LexTokenKind::KW_F16IMAGE2_D_ARRAY:
    case LexTokenKind::KW_F16IMAGE2_DMS:
    case LexTokenKind::KW_F16IMAGE2_DMS_ARRAY:
    case LexTokenKind::KW_F16IMAGE2_D_RECT:
    case LexTokenKind::KW_F16IMAGE3_D:
    case LexTokenKind::KW_F16IMAGE_BUFFER:
    case LexTokenKind::KW_F16IMAGE_CUBE:
    case LexTokenKind::KW_F16IMAGE_CUBE_ARRAY:
    case LexTokenKind::KW_F16MAT2:
    case LexTokenKind::KW_F16MAT2X2:
    case LexTokenKind::KW_F16MAT2X3:
    case LexTokenKind::KW_F16MAT2X4:
    case LexTokenKind::KW_F16MAT3:
    case LexTokenKind::KW_F16MAT3X2:
    case LexTokenKind::KW_F16MAT3X3:
    case LexTokenKind::KW_F16MAT3X4:
    case LexTokenKind::KW_F16MAT4:
    case LexTokenKind::KW_F16MAT4X2:
    case LexTokenKind::KW_F16MAT4X3:
    case LexTokenKind::KW_F16MAT4X4:
    case LexTokenKind::KW_F16SAMPLER1_D:
    case LexTokenKind::KW_F16SAMPLER1_D_ARRAY:
    case LexTokenKind::KW_F16SAMPLER1_D_ARRAY_SHADOW:
    case LexTokenKind::KW_F16SAMPLER1_D_SHADOW:
    case LexTokenKind::KW_F16SAMPLER2_D:
    case LexTokenKind::KW_F16SAMPLER2_D_ARRAY:
    case LexTokenKind::KW_F16SAMPLER2_D_ARRAY_SHADOW:
    case LexTokenKind::KW_F16SAMPLER2_DMS:
    case LexTokenKind::KW_F16SAMPLER2_DMS_ARRAY:
    case LexTokenKind::KW_F16SAMPLER2_D_RECT:
    case LexTokenKind::KW_F16SAMPLER2_D_RECT_SHADOW:
    case LexTokenKind::KW_F16SAMPLER2_D_SHADOW:
    case LexTokenKind::KW_F16SAMPLER3_D:
    case LexTokenKind::KW_F16SAMPLER_BUFFER:
    case LexTokenKind::KW_F16SAMPLER_CUBE:
    case LexTokenKind::KW_F16SAMPLER_CUBE_ARRAY:
    case LexTokenKind::KW_F16SAMPLER_CUBE_ARRAY_SHADOW:
    case LexTokenKind::KW_F16SAMPLER_CUBE_SHADOW:
    case LexTokenKind::KW_F16SUBPASS_INPUT:
    case LexTokenKind::KW_F16SUBPASS_INPUT_MS:
    case LexTokenKind::KW_F16TEXTURE1_D:
    case LexTokenKind::KW_F16TEXTURE1_D_ARRAY:
    case LexTokenKind::KW_F16TEXTURE2_D:
    case LexTokenKind::KW_F16TEXTURE2_D_ARRAY:
    case LexTokenKind::KW_F16TEXTURE2_DMS:
    case LexTokenKind::KW_F16TEXTURE2_DMS_ARRAY:
    case LexTokenKind::KW_F16TEXTURE2_D_RECT:
    case LexTokenKind::KW_F16TEXTURE3_D:
    case LexTokenKind::KW_F16TEXTURE_BUFFER:
    case LexTokenKind::KW_F16TEXTURE_CUBE:
    case LexTokenKind::KW_F16TEXTURE_CUBE_ARRAY:
    case LexTokenKind::KW_F16VEC2:
    case LexTokenKind::KW_F16VEC3:
    case LexTokenKind::KW_F16VEC4:
    case LexTokenKind::KW_F32MAT2:
    case LexTokenKind::KW_F32MAT2X2:
    case LexTokenKind::KW_F32MAT2X3:
    case LexTokenKind::KW_F32MAT2X4:
    case LexTokenKind::KW_F32MAT3:
    case LexTokenKind::KW_F32MAT3X2:
    case LexTokenKind::KW_F32MAT3X3:
    case LexTokenKind::KW_F32MAT3X4:
    case LexTokenKind::KW_F32MAT4:
    case LexTokenKind::KW_F32MAT4X2:
    case LexTokenKind::KW_F32MAT4X3:
    case LexTokenKind::KW_F32MAT4X4:
    case LexTokenKind::KW_F32VEC2:
    case LexTokenKind::KW_F32VEC3:
    case LexTokenKind::KW_F32VEC4:
    case LexTokenKind::KW_F64MAT2:
    case LexTokenKind::KW_F64MAT2X2:
    case LexTokenKind::KW_F64MAT2X3:
    case LexTokenKind::KW_F64MAT2X4:
    case LexTokenKind::KW_F64MAT3:
    case LexTokenKind::KW_F64MAT3X2:
    case LexTokenKind::KW_F64MAT3X3:
    case LexTokenKind::KW_F64MAT3X4:
    case LexTokenKind::KW_F64MAT4:
    case LexTokenKind::KW_F64MAT4X2:
    case LexTokenKind::KW_F64MAT4X3:
    case LexTokenKind::KW_F64MAT4X4:
    case LexTokenKind::KW_F64VEC2:
    case LexTokenKind::KW_F64VEC3:
    case LexTokenKind::KW_F64VEC4:
    case LexTokenKind::KW_FCOOPMAT_NV:
    case LexTokenKind::KW_FE4M3VEC2:
    case LexTokenKind::KW_FE4M3VEC3:
    case LexTokenKind::KW_FE4M3VEC4:
    case LexTokenKind::KW_FE5M2VEC2:
    case LexTokenKind::KW_FE5M2VEC3:
    case LexTokenKind::KW_FE5M2VEC4:
    case LexTokenKind::KW_FLAT:
    case LexTokenKind::KW_FLOAT:
    case LexTokenKind::KW_FLOAT16_T:
    case LexTokenKind::KW_FLOAT32_T:
    case LexTokenKind::KW_FLOAT64_T:
    case LexTokenKind::KW_FLOATE4M3_T:
    case LexTokenKind::KW_FLOATE5M2_T:
    case LexTokenKind::KW_FOR:
    case LexTokenKind::KW_HIGHP:
    case LexTokenKind::KW_HIT_ATTRIBUTE_EXT:
    case LexTokenKind::KW_HIT_ATTRIBUTE_NV:
    case LexTokenKind::KW_HIT_OBJECT_ATTRIBUTE_NV:
    case LexTokenKind::KW_HIT_OBJECT_NV:
    case LexTokenKind::KW_I16VEC2:
    case LexTokenKind::KW_I16VEC3:
    case LexTokenKind::KW_I16VEC4:
    case LexTokenKind::KW_I32VEC2:
    case LexTokenKind::KW_I32VEC3:
    case LexTokenKind::KW_I32VEC4:
    case LexTokenKind::KW_I64IMAGE1_D:
    case LexTokenKind::KW_I64IMAGE1_D_ARRAY:
    case LexTokenKind::KW_I64IMAGE2_D:
    case LexTokenKind::KW_I64IMAGE2_D_ARRAY:
    case LexTokenKind::KW_I64IMAGE2_DMS:
    case LexTokenKind::KW_I64IMAGE2_DMS_ARRAY:
    case LexTokenKind::KW_I64IMAGE2_D_RECT:
    case LexTokenKind::KW_I64IMAGE3_D:
    case LexTokenKind::KW_I64IMAGE_BUFFER:
    case LexTokenKind::KW_I64IMAGE_CUBE:
    case LexTokenKind::KW_I64IMAGE_CUBE_ARRAY:
    case LexTokenKind::KW_I64VEC2:
    case LexTokenKind::KW_I64VEC3:
    case LexTokenKind::KW_I64VEC4:
    case LexTokenKind::KW_I8VEC2:
    case LexTokenKind::KW_I8VEC3:
    case LexTokenKind::KW_I8VEC4:
    case LexTokenKind::KW_IATTACHMENT_EXT:
    case LexTokenKind::KW_ICOOPMAT_NV:
    case LexTokenKind::KW_IF:
    case LexTokenKind::KW_IGNORE_INTERSECTION_EXT:
    case LexTokenKind::KW_IIMAGE_1_D:
    case LexTokenKind::KW_IIMAGE_1_D_ARRAY:
    case LexTokenKind::KW_IIMAGE_2_D:
    case LexTokenKind::KW_IIMAGE_2_D_ARRAY:
    case LexTokenKind::KW_IIMAGE_2_DMS:
    case LexTokenKind::KW_IIMAGE_2_DMS_ARRAY:
    case LexTokenKind::KW_IIMAGE_2_D_RECT:
    case LexTokenKind::KW_IIMAGE_3_D:
    case LexTokenKind::KW_IIMAGE_BUFFER:
    case LexTokenKind::KW_IIMAGE_CUBE:
    case LexTokenKind::KW_IIMAGE_CUBE_ARRAY:
    case LexTokenKind::KW_IMAGE_1_D:
    case LexTokenKind::KW_IMAGE_1_D_ARRAY:
    case LexTokenKind::KW_IMAGE_2_D:
    case LexTokenKind::KW_IMAGE_2_D_ARRAY:
    case LexTokenKind::KW_IMAGE_2_DMS:
    case LexTokenKind::KW_IMAGE_2_DMS_ARRAY:
    case LexTokenKind::KW_IMAGE_2_D_RECT:
    case LexTokenKind::KW_IMAGE_3_D:
    case LexTokenKind::KW_IMAGE_BUFFER:
    case LexTokenKind::KW_IMAGE_CUBE:
    case LexTokenKind::KW_IMAGE_CUBE_ARRAY:
    case LexTokenKind::KW_IN:
    case LexTokenKind::KW_INOUT:
    case LexTokenKind::KW_INT:
    case LexTokenKind::KW_INT16_T:
    case LexTokenKind::KW_INT32_T:
    case LexTokenKind::KW_INT64_T:
    case LexTokenKind::KW_INT8_T:
    case LexTokenKind::KW_INVARIANT:
    case LexTokenKind::KW_ISAMPLER_1_D:
    case LexTokenKind::KW_ISAMPLER_1_D_ARRAY:
    case LexTokenKind::KW_ISAMPLER_2_D:
    case LexTokenKind::KW_ISAMPLER_2_D_ARRAY:
    case LexTokenKind::KW_ISAMPLER_2_DMS:
    case LexTokenKind::KW_ISAMPLER_2_DMS_ARRAY:
    case LexTokenKind::KW_ISAMPLER_2_D_RECT:
    case LexTokenKind::KW_ISAMPLER_3_D:
    case LexTokenKind::KW_ISAMPLER_BUFFER:
    case LexTokenKind::KW_ISAMPLER_CUBE:
    case LexTokenKind::KW_ISAMPLER_CUBE_ARRAY:
    case LexTokenKind::KW_ISUBPASS_INPUT:
    case LexTokenKind::KW_ISUBPASS_INPUT_MS:
    case LexTokenKind::KW_ITEXTURE1_D:
    case LexTokenKind::KW_ITEXTURE1_D_ARRAY:
    case LexTokenKind::KW_ITEXTURE2_D:
    case LexTokenKind::KW_ITEXTURE2_D_ARRAY:
    case LexTokenKind::KW_ITEXTURE2_DMS:
    case LexTokenKind::KW_ITEXTURE2_DMS_ARRAY:
    case LexTokenKind::KW_ITEXTURE2_D_RECT:
    case LexTokenKind::KW_ITEXTURE3_D:
    case LexTokenKind::KW_ITEXTURE_BUFFER:
    case LexTokenKind::KW_ITEXTURE_CUBE:
    case LexTokenKind::KW_ITEXTURE_CUBE_ARRAY:
    case LexTokenKind::KW_IVEC_2:
    case LexTokenKind::KW_IVEC_3:
    case LexTokenKind::KW_IVEC_4:
    case LexTokenKind::KW_LAYOUT:
    case LexTokenKind::KW_LOWP:
    case LexTokenKind::KW_MAT_2:
    case LexTokenKind::KW_MAT_2X_2:
    case LexTokenKind::KW_MAT_2X_3:
    case LexTokenKind::KW_MAT_2X_4:
    case LexTokenKind::KW_MAT_3:
    case LexTokenKind::KW_MAT_3X_2:
    case LexTokenKind::KW_MAT_3X_3:
    case LexTokenKind::KW_MAT_3X_4:
    case LexTokenKind::KW_MAT_4:
    case LexTokenKind::KW_MAT_4X_2:
    case LexTokenKind::KW_MAT_4X_3:
    case LexTokenKind::KW_MAT_4X_4:
    case LexTokenKind::KW_MEDIUMP:
    case LexTokenKind::KW_NONPRIVATE:
    case LexTokenKind::KW_NONTEMPORAL:
    case LexTokenKind::KW_NONUNIFORM_EXT:
    case LexTokenKind::KW_NOPERSPECTIVE:
    case LexTokenKind::KW_OUT:
    case LexTokenKind::KW_PACKED:
    case LexTokenKind::KW_PATCH:
    case LexTokenKind::KW_PERPRIMITIVE_EXT:
    case LexTokenKind::KW_PERPRIMITIVE_NV:
    case LexTokenKind::KW_PERVERTEX_EXT:
    case LexTokenKind::KW_PERVERTEX_NV:
    case LexTokenKind::KW_PERVIEW_NV:
    case LexTokenKind::KW_PRECISE:
    case LexTokenKind::KW_PRECISION:
    case LexTokenKind::KW_QUEUEFAMILYCOHERENT:
    case LexTokenKind::KW_RAY_PAYLOAD_EXT:
    case LexTokenKind::KW_RAY_PAYLOAD_IN_EXT:
    case LexTokenKind::KW_RAY_PAYLOAD_IN_NV:
    case LexTokenKind::KW_RAY_PAYLOAD_NV:
    case LexTokenKind::KW_RAY_QUERY_EXT:
    case LexTokenKind::KW_READONLY:
    case LexTokenKind::KW_RESOURCE:
    case LexTokenKind::KW_RESTRICT:
    case LexTokenKind::KW_RETURN:
    case LexTokenKind::KW_SAMPLE:
    case LexTokenKind::KW_SAMPLER:
    case LexTokenKind::KW_SAMPLER_1_D:
    case LexTokenKind::KW_SAMPLER_1_D_ARRAY:
    case LexTokenKind::KW_SAMPLER_1_D_ARRAY_SHADOW:
    case LexTokenKind::KW_SAMPLER_1_D_SHADOW:
    case LexTokenKind::KW_SAMPLER_2_D:
    case LexTokenKind::KW_SAMPLER_2_D_ARRAY:
    case LexTokenKind::KW_SAMPLER_2_D_ARRAY_SHADOW:
    case LexTokenKind::KW_SAMPLER_2_DMS:
    case LexTokenKind::KW_SAMPLER_2_DMS_ARRAY:
    case LexTokenKind::KW_SAMPLER_2_D_RECT:
    case LexTokenKind::KW_SAMPLER_2_D_RECT_SHADOW:
    case LexTokenKind::KW_SAMPLER_2_D_SHADOW:
    case LexTokenKind::KW_SAMPLER_3_D:
    case LexTokenKind::KW_SAMPLER_BUFFER:
    case LexTokenKind::KW_SAMPLER_CUBE:
    case LexTokenKind::KW_SAMPLER_CUBE_ARRAY:
    case LexTokenKind::KW_SAMPLER_CUBE_ARRAY_SHADOW:
    case LexTokenKind::KW_SAMPLER_CUBE_SHADOW:
    case LexTokenKind::KW_SAMPLER_EXTERNAL_OES:
    case LexTokenKind::KW_SAMPLER_SHADOW:
    case LexTokenKind::KW_SHADERCALLCOHERENT:
    case LexTokenKind::KW_SHARED:
    case LexTokenKind::KW_SMOOTH:
    case LexTokenKind::KW_SPIRV_BY_REFERENCE:
    case LexTokenKind::KW_SPIRV_DECORATE:
    case LexTokenKind::KW_SPIRV_DECORATE_ID:
    case LexTokenKind::KW_SPIRV_DECORATE_STRING:
    case LexTokenKind::KW_SPIRV_EXECUTION_MODE:
    case LexTokenKind::KW_SPIRV_EXECUTION_MODE_ID:
    case LexTokenKind::KW_SPIRV_INSTRUCTION:
    case LexTokenKind::KW_SPIRV_LITERAL:
    case LexTokenKind::KW_SPIRV_STORAGE_CLASS:
    case LexTokenKind::KW_SPIRV_TYPE:
    case LexTokenKind::KW_STRUCT:
    case LexTokenKind::KW_SUBGROUPCOHERENT:
    case LexTokenKind::KW_SUBPASS_INPUT:
    case LexTokenKind::KW_SUBPASS_INPUT_MS:
    case LexTokenKind::KW_SUBROUTINE:
    case LexTokenKind::KW_SUPERP:
    case LexTokenKind::KW_SWITCH:
    case LexTokenKind::KW_TASK_NV:
    case LexTokenKind::KW_TASK_PAYLOAD_SHARED_EXT:
    case LexTokenKind::KW_TENSOR_ARM:
    case LexTokenKind::KW_TENSOR_LAYOUT_NV:
    case LexTokenKind::KW_TENSOR_VIEW_NV:
    case LexTokenKind::KW_TERMINATE_INVOCATION:
    case LexTokenKind::KW_TERMINATE_RAY_EXT:
    case LexTokenKind::KW_TEXTURE1_D:
    case LexTokenKind::KW_TEXTURE1_D_ARRAY:
    case LexTokenKind::KW_TEXTURE2_D:
    case LexTokenKind::KW_TEXTURE2_D_ARRAY:
    case LexTokenKind::KW_TEXTURE2_DMS:
    case LexTokenKind::KW_TEXTURE2_DMS_ARRAY:
    case LexTokenKind::KW_TEXTURE2_D_RECT:
    case LexTokenKind::KW_TEXTURE3_D:
    case LexTokenKind::KW_TEXTURE_BUFFER:
    case LexTokenKind::KW_TEXTURE_CUBE:
    case LexTokenKind::KW_TEXTURE_CUBE_ARRAY:
    case LexTokenKind::KW_TILE_IMAGE_EXT:
    case LexTokenKind::KW_U16VEC2:
    case LexTokenKind::KW_U16VEC3:
    case LexTokenKind::KW_U16VEC4:
    case LexTokenKind::KW_U32VEC2:
    case LexTokenKind::KW_U32VEC3:
    case LexTokenKind::KW_U32VEC4:
    case LexTokenKind::KW_U64IMAGE1_D:
    case LexTokenKind::KW_U64IMAGE1_D_ARRAY:
    case LexTokenKind::KW_U64IMAGE2_D:
    case LexTokenKind::KW_U64IMAGE2_D_ARRAY:
    case LexTokenKind::KW_U64IMAGE2_DMS:
    case LexTokenKind::KW_U64IMAGE2_DMS_ARRAY:
    case LexTokenKind::KW_U64IMAGE2_D_RECT:
    case LexTokenKind::KW_U64IMAGE3_D:
    case LexTokenKind::KW_U64IMAGE_BUFFER:
    case LexTokenKind::KW_U64IMAGE_CUBE:
    case LexTokenKind::KW_U64IMAGE_CUBE_ARRAY:
    case LexTokenKind::KW_U64VEC2:
    case LexTokenKind::KW_U64VEC3:
    case LexTokenKind::KW_U64VEC4:
    case LexTokenKind::KW_U8VEC2:
    case LexTokenKind::KW_U8VEC3:
    case LexTokenKind::KW_U8VEC4:
    case LexTokenKind::KW_UATTACHMENT_EXT:
    case LexTokenKind::KW_UCOOPMAT_NV:
    case LexTokenKind::KW_UIMAGE_1_D:
    case LexTokenKind::KW_UIMAGE_1_D_ARRAY:
    case LexTokenKind::KW_UIMAGE_2_D:
    case LexTokenKind::KW_UIMAGE_2_D_ARRAY:
    case LexTokenKind::KW_UIMAGE_2_DMS:
    case LexTokenKind::KW_UIMAGE_2_DMS_ARRAY:
    case LexTokenKind::KW_UIMAGE_2_D_RECT:
    case LexTokenKind::KW_UIMAGE_3_D:
    case LexTokenKind::KW_UIMAGE_BUFFER:
    case LexTokenKind::KW_UIMAGE_CUBE:
    case LexTokenKind::KW_UIMAGE_CUBE_ARRAY:
    case LexTokenKind::KW_UINT:
    case LexTokenKind::KW_UINT16_T:
    case LexTokenKind::KW_UINT32_T:
    case LexTokenKind::KW_UINT64_T:
    case LexTokenKind::KW_UINT8_T:
    case LexTokenKind::KW_UNIFORM:
    case LexTokenKind::KW_USAMPLER_1_D:
    case LexTokenKind::KW_USAMPLER_1_D_ARRAY:
    case LexTokenKind::KW_USAMPLER_2_D:
    case LexTokenKind::KW_USAMPLER_2_D_ARRAY:
    case LexTokenKind::KW_USAMPLER_2_DMS:
    case LexTokenKind::KW_USAMPLER_2_DMS_ARRAY:
    case LexTokenKind::KW_USAMPLER_2_D_RECT:
    case LexTokenKind::KW_USAMPLER_3_D:
    case LexTokenKind::KW_USAMPLER_BUFFER:
    case LexTokenKind::KW_USAMPLER_CUBE:
    case LexTokenKind::KW_USAMPLER_CUBE_ARRAY:
    case LexTokenKind::KW_USUBPASS_INPUT:
    case LexTokenKind::KW_USUBPASS_INPUT_MS:
    case LexTokenKind::KW_UTEXTURE1_D:
    case LexTokenKind::KW_UTEXTURE1_D_ARRAY:
    case LexTokenKind::KW_UTEXTURE2_D:
    case LexTokenKind::KW_UTEXTURE2_D_ARRAY:
    case LexTokenKind::KW_UTEXTURE2_DMS:
    case LexTokenKind::KW_UTEXTURE2_DMS_ARRAY:
    case LexTokenKind::KW_UTEXTURE2_D_RECT:
    case LexTokenKind::KW_UTEXTURE3_D:
    case LexTokenKind::KW_UTEXTURE_BUFFER:
    case LexTokenKind::KW_UTEXTURE_CUBE:
    case LexTokenKind::KW_UTEXTURE_CUBE_ARRAY:
    case LexTokenKind::KW_UVEC_2:
    case LexTokenKind::KW_UVEC_3:
    case LexTokenKind::KW_UVEC_4:
    case LexTokenKind::KW_VARYING:
    case LexTokenKind::KW_VEC_2:
    case LexTokenKind::KW_VEC_3:
    case LexTokenKind::KW_VEC_4:
    case LexTokenKind::KW_VOID:
    case LexTokenKind::KW_VOLATILE:
    case LexTokenKind::KW_WHILE:
    case LexTokenKind::KW_WORKGROUPCOHERENT:
    case LexTokenKind::KW_WRITEONLY:                    return LexTokenCategory::KEYWORD;
    case LexTokenKind::ERROR_INVALID_CHARACTER:
    case LexTokenKind::ERROR_UNSUPPORTED_OPERATOR:
    case LexTokenKind::ERROR_NUL_CHARACTER:
    case LexTokenKind::ERROR_INVALID_NUMBER:
    case LexTokenKind::ERROR_UNSUPPORTED_LITERAL:
    case LexTokenKind::ERROR_UNTERMINATED_COMMENT:
    case LexTokenKind::ERROR_INVALID_COMMENT:
    case LexTokenKind::ERROR_STRING_LITERAL:
    case LexTokenKind::ERROR_INVALID_STRING:
    case LexTokenKind::ERROR_UNTERMINATED_STRING:
    case LexTokenKind::ERROR_IDENTIFIER_TOO_LONG:
    case LexTokenKind::ERROR_PREPROCESSOR_DIRECTIVE:
    case LexTokenKind::ERROR_INVALID_OPTIONS:
    case LexTokenKind::ERROR_SOURCE_TOO_LARGE:          return LexTokenCategory::ERROR;
    }

    return LexTokenCategory::ERROR;
}
}
