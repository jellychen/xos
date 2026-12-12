/**
 * @file sp-builtin-call.cc
 * @brief Resolves scalar, vector and matrix built-ins using static overload families.
 */

#include "sp-state.h"
#include <algorithm>
#include <iterator>
#include <optional>

namespace GLSL {

namespace {

using B = IrBasicType;
using O = IrOperatorKind;

/**
 * @brief Exact argument and return shapes shared by built-in overload families.
 */
enum class Shape {
    REAL,
    SIGNED,
    BOOLEAN,
    BOOLEAN_REDUCE,
    VECTOR_EQUALITY,
    VECTOR_ORDER,
    CLASSIFY,
    FLOAT_TO_INT,
    FLOAT_TO_UINT,
    INT_TO_FLOAT,
    UINT_TO_FLOAT,
    PACK2,
    PACK4,
    UNPACK2,
    UNPACK4,
    REAL_PAIR,
    FRACTIONAL_PARTS,
    EXPONENT,
    PACK_DOUBLE,
    UNPACK_DOUBLE,
    SAMPLE_INTERPOLATION,
    OFFSET_INTERPOLATION,
    CENTROID_INTERPOLATION,
    INT_CARRY,
    INT_EXTENDED,
    BIT_QUERY,
    BIT_REVERSE,
    BIT_EXTRACT,
    BIT_INSERT,
    NUMERIC_BOUNDS,
    REAL_BOUNDS,
    STEP,
    SMOOTH_STEP,
    MIX,
    LENGTH,
    DISTANCE,
    DOT,
    CROSS,
    REFRACT,
    MATRIX_INVERSE,
    MATRIX_TRANSPOSE,
    MATRIX_DETERMINANT,
    MATRIX_COMPONENTS,
    OUTER_PRODUCT,
};

/**
 * @brief Associates a built-in spelling and arity with its shared overload rule.
 */
struct Builtin {
    /**
     * @brief Source identifier used for ordered lookup.
     */
    std::string_view name_;

    /**
     * @brief Operator assigned by a matching call.
     */
    O op_;

    /**
     * @brief Rule to check against the supplied argument types.
     */
    Shape shape_;

    /**
     * @brief Number of typed arguments required by the overload.
     */
    unsigned count_;

    /**
     * @brief Whether matching floating-point overloads also accept double components.
     */
    bool double_;
};

/**
 * @brief Statically sorted by spelling, with overloads of a name kept adjacent.
 */
constexpr Builtin kBuiltins[] = {
    {                  "abs",                   O::EOpAbs,                 Shape::SIGNED, 1,  true},
    {                 "acos",                  O::EOpAcos,                   Shape::REAL, 1, false},
    {                "acosh",                 O::EOpAcosh,                   Shape::REAL, 1, false},
    {                  "all",                   O::EOpAll,         Shape::BOOLEAN_REDUCE, 1, false},
    {                  "any",                   O::EOpAny,         Shape::BOOLEAN_REDUCE, 1, false},
    {                 "asin",                  O::EOpAsin,                   Shape::REAL, 1, false},
    {                "asinh",                 O::EOpAsinh,                   Shape::REAL, 1, false},
    {                 "atan",                  O::EOpAtan,                   Shape::REAL, 1, false},
    {                 "atan",                  O::EOpAtan,              Shape::REAL_PAIR, 2, false},
    {                "atanh",                 O::EOpAtanh,                   Shape::REAL, 1, false},
    {             "bitCount",              O::EOpBitCount,              Shape::BIT_QUERY, 1, false},
    {      "bitfieldExtract",       O::EOpBitfieldExtract,            Shape::BIT_EXTRACT, 3, false},
    {       "bitfieldInsert",        O::EOpBitfieldInsert,             Shape::BIT_INSERT, 4, false},
    {      "bitfieldReverse",       O::EOpBitFieldReverse,            Shape::BIT_REVERSE, 1, false},
    {                 "ceil",                  O::EOpCeil,                   Shape::REAL, 1,  true},
    {                "clamp",                 O::EOpClamp,         Shape::NUMERIC_BOUNDS, 3,  true},
    {                  "cos",                   O::EOpCos,                   Shape::REAL, 1, false},
    {                 "cosh",                  O::EOpCosh,                   Shape::REAL, 1, false},
    {                "cross",                 O::EOpCross,                  Shape::CROSS, 2,  true},
    {                 "dFdx",                  O::EOpDPdx,                   Shape::REAL, 1, false},
    {           "dFdxCoarse",            O::EOpDPdxCoarse,                   Shape::REAL, 1, false},
    {             "dFdxFine",              O::EOpDPdxFine,                   Shape::REAL, 1, false},
    {                 "dFdy",                  O::EOpDPdy,                   Shape::REAL, 1, false},
    {           "dFdyCoarse",            O::EOpDPdyCoarse,                   Shape::REAL, 1, false},
    {             "dFdyFine",              O::EOpDPdyFine,                   Shape::REAL, 1, false},
    {              "degrees",               O::EOpDegrees,                   Shape::REAL, 1, false},
    {          "determinant",           O::EOpDeterminant,     Shape::MATRIX_DETERMINANT, 1,  true},
    {             "distance",              O::EOpDistance,               Shape::DISTANCE, 2,  true},
    {                  "dot",                   O::EOpDot,                    Shape::DOT, 2,  true},
    {                "equal",           O::EOpVectorEqual,        Shape::VECTOR_EQUALITY, 2,  true},
    {                  "exp",                   O::EOpExp,                   Shape::REAL, 1, false},
    {                 "exp2",                  O::EOpExp2,                   Shape::REAL, 1, false},
    {          "faceforward",           O::EOpFaceForward,              Shape::REAL_PAIR, 3,  true},
    {              "findLSB",               O::EOpFindLSB,              Shape::BIT_QUERY, 1, false},
    {              "findMSB",               O::EOpFindMSB,              Shape::BIT_QUERY, 1, false},
    {       "floatBitsToInt",        O::EOpFloatBitsToInt,           Shape::FLOAT_TO_INT, 1, false},
    {      "floatBitsToUint",       O::EOpFloatBitsToUint,          Shape::FLOAT_TO_UINT, 1, false},
    {                "floor",                 O::EOpFloor,                   Shape::REAL, 1,  true},
    {                  "fma",                   O::EOpFma,              Shape::REAL_PAIR, 3,  true},
    {                "fract",                 O::EOpFract,                   Shape::REAL, 1,  true},
    {                "frexp",                 O::EOpFrexp,               Shape::EXPONENT, 2,  true},
    {               "fwidth",                O::EOpFwidth,                   Shape::REAL, 1, false},
    {         "fwidthCoarse",          O::EOpFwidthCoarse,                   Shape::REAL, 1, false},
    {           "fwidthFine",            O::EOpFwidthFine,                   Shape::REAL, 1, false},
    {          "greaterThan",           O::EOpGreaterThan,           Shape::VECTOR_ORDER, 2,  true},
    {     "greaterThanEqual",      O::EOpGreaterThanEqual,           Shape::VECTOR_ORDER, 2,  true},
    {         "imulExtended",          O::EOpIMulExtended,           Shape::INT_EXTENDED, 4, false},
    {       "intBitsToFloat",        O::EOpIntBitsToFloat,           Shape::INT_TO_FLOAT, 1, false},
    {"interpolateAtCentroid", O::EOpInterpolateAtCentroid, Shape::CENTROID_INTERPOLATION, 1, false},
    {  "interpolateAtOffset",   O::EOpInterpolateAtOffset,   Shape::OFFSET_INTERPOLATION, 2, false},
    {  "interpolateAtSample",   O::EOpInterpolateAtSample,   Shape::SAMPLE_INTERPOLATION, 2, false},
    {              "inverse",         O::EOpMatrixInverse,         Shape::MATRIX_INVERSE, 1, false},
    {          "inversesqrt",           O::EOpInverseSqrt,                   Shape::REAL, 1,  true},
    {                "isinf",                 O::EOpIsInf,               Shape::CLASSIFY, 1,  true},
    {                "isnan",                 O::EOpIsNan,               Shape::CLASSIFY, 1,  true},
    {                "ldexp",                 O::EOpLdexp,               Shape::EXPONENT, 2,  true},
    {               "length",                O::EOpLength,                 Shape::LENGTH, 1,  true},
    {             "lessThan",              O::EOpLessThan,           Shape::VECTOR_ORDER, 2,  true},
    {        "lessThanEqual",         O::EOpLessThanEqual,           Shape::VECTOR_ORDER, 2,  true},
    {                  "log",                   O::EOpLog,                   Shape::REAL, 1, false},
    {                 "log2",                  O::EOpLog2,                   Shape::REAL, 1, false},
    {       "matrixCompMult",                   O::EOpMul,      Shape::MATRIX_COMPONENTS, 2, false},
    {                  "max",                   O::EOpMax,         Shape::NUMERIC_BOUNDS, 2,  true},
    {                  "min",                   O::EOpMin,         Shape::NUMERIC_BOUNDS, 2,  true},
    {                  "mix",                   O::EOpMix,                    Shape::MIX, 3,  true},
    {                  "mod",                   O::EOpMod,            Shape::REAL_BOUNDS, 2,  true},
    {                 "modf",                  O::EOpModf,       Shape::FRACTIONAL_PARTS, 2,  true},
    {            "normalize",             O::EOpNormalize,                   Shape::REAL, 1,  true},
    {                  "not",      O::EOpVectorLogicalNot,                Shape::BOOLEAN, 1, false},
    {             "notEqual",        O::EOpVectorNotEqual,        Shape::VECTOR_EQUALITY, 2,  true},
    {         "outerProduct",          O::EOpOuterProduct,          Shape::OUTER_PRODUCT, 2,  true},
    {       "packDouble2x32",        O::EOpPackDouble2x32,            Shape::PACK_DOUBLE, 1, false},
    {         "packHalf2x16",          O::EOpPackHalf2x16,                  Shape::PACK2, 1, false},
    {        "packSnorm2x16",         O::EOpPackSnorm2x16,                  Shape::PACK2, 1, false},
    {         "packSnorm4x8",          O::EOpPackSnorm4x8,                  Shape::PACK4, 1, false},
    {        "packUnorm2x16",         O::EOpPackUnorm2x16,                  Shape::PACK2, 1, false},
    {         "packUnorm4x8",          O::EOpPackUnorm4x8,                  Shape::PACK4, 1, false},
    {                  "pow",                   O::EOpPow,              Shape::REAL_PAIR, 2, false},
    {              "radians",               O::EOpRadians,                   Shape::REAL, 1, false},
    {              "reflect",               O::EOpReflect,              Shape::REAL_PAIR, 2,  true},
    {              "refract",               O::EOpRefract,                Shape::REFRACT, 3,  true},
    {                "round",                 O::EOpRound,                   Shape::REAL, 1,  true},
    {            "roundEven",             O::EOpRoundEven,                   Shape::REAL, 1,  true},
    {                 "sign",                  O::EOpSign,                 Shape::SIGNED, 1,  true},
    {                  "sin",                   O::EOpSin,                   Shape::REAL, 1, false},
    {                 "sinh",                  O::EOpSinh,                   Shape::REAL, 1, false},
    {           "smoothstep",            O::EOpSmoothStep,            Shape::SMOOTH_STEP, 3,  true},
    {                 "sqrt",                  O::EOpSqrt,                   Shape::REAL, 1,  true},
    {                 "step",                  O::EOpStep,                   Shape::STEP, 2,  true},
    {                  "tan",                   O::EOpTan,                   Shape::REAL, 1, false},
    {                 "tanh",                  O::EOpTanh,                   Shape::REAL, 1, false},

    {            "transpose",             O::EOpTranspose,       Shape::MATRIX_TRANSPOSE, 1, false},
    {                "trunc",                 O::EOpTrunc,                   Shape::REAL, 1,  true},
    {            "uaddCarry",              O::EOpAddCarry,              Shape::INT_CARRY, 3, false},
    {      "uintBitsToFloat",       O::EOpUintBitsToFloat,          Shape::UINT_TO_FLOAT, 1, false},
    {         "umulExtended",          O::EOpUMulExtended,           Shape::INT_EXTENDED, 4, false},
    {     "unpackDouble2x32",      O::EOpUnpackDouble2x32,          Shape::UNPACK_DOUBLE, 1, false},
    {       "unpackHalf2x16",        O::EOpUnpackHalf2x16,                Shape::UNPACK2, 1, false},
    {      "unpackSnorm2x16",       O::EOpUnpackSnorm2x16,                Shape::UNPACK2, 1, false},
    {       "unpackSnorm4x8",        O::EOpUnpackSnorm4x8,                Shape::UNPACK4, 1, false},
    {      "unpackUnorm2x16",       O::EOpUnpackUnorm2x16,                Shape::UNPACK2, 1, false},
    {       "unpackUnorm4x8",        O::EOpUnpackUnorm4x8,                Shape::UNPACK4, 1, false},
    {           "usubBorrow",             O::EOpSubBorrow,              Shape::INT_CARRY, 3, false},
};

/**
 * @brief Verifies the binary search order without a test-time dependency.
 * @return Whether all spellings are in ascending order.
 */
constexpr bool SortedBuiltins() noexcept {
    for (std::size_t i = 1; i < std::size(kBuiltins); ++i) {
        if (kBuiltins[i - 1].name_ > kBuiltins[i].name_) {
            return false;
        }
    }

    return true;
}

static_assert(SortedBuiltins());

/**
 * @brief Checks the scalar/vector families described by a built-in prototype.
 * @param type Argument type.
 * @param basic Scalar component of the prototype.
 * @param width Scalar or vector width of the prototype.
 * @return Whether the argument needs no conversion.
 */
bool Value(const IrType& type, B basic, unsigned width) noexcept {
    return type.basic_type_ == basic && type.vector_size_ == width && type.matrix_cols_ == 0 &&
           type.array_sizes_ == nullptr && !type.vector1_ && !type.coopvec_nv_ &&
           !type.coopmat_khr_ && !type.coopmat_nv_ && type.tensor_rank_arm_ == 0;
}

/**
 * @brief Checks an overload family and computes its result without changing the argument nodes.
 * @param builtin Exact spelling and prototype family.
 * @param args Ordered argument types, padded with null pointers.
 * @param result Destination for the matched return shape.
 * @param half_available Whether the source version exposes half-float overloads.
 * @param version Language version controlling Boolean selector overloads of mix.
 * @param essl Whether this shader uses the embedded profile.
 * @return Whether the argument list corresponds to an exact overload in this family.
 */
bool MatchBuiltin(
    const Builtin&       builtin,
    const IrType* const* args,
    IrType&              result,
    bool                 half_available,
    int                  version,
    bool                 essl) noexcept {
    const auto  shape = builtin.shape_;
    const auto& first = *args[0];
    const auto  basic = first.basic_type_;
    const bool  half  = half_available && basic == B::EbtFloat16;
    if (shape == Shape::MATRIX_INVERSE || shape == Shape::MATRIX_TRANSPOSE ||
        shape == Shape::MATRIX_DETERMINANT || shape == Shape::MATRIX_COMPONENTS) {
        if ((!half && basic != B::EbtFloat && basic != B::EbtDouble) ||
            first.array_sizes_ != nullptr || first.matrix_cols_ < 2 || first.matrix_cols_ > 4 ||
            first.matrix_rows_ < 2 || first.matrix_rows_ > 4 ||
            ((shape == Shape::MATRIX_INVERSE || shape == Shape::MATRIX_DETERMINANT) &&
             first.matrix_cols_ != first.matrix_rows_)) {
            return false;
        }
        if (shape == Shape::MATRIX_COMPONENTS &&
            (args[1]->basic_type_ != first.basic_type_ || args[1]->array_sizes_ != nullptr ||
             args[1]->matrix_cols_ != first.matrix_cols_ ||
             args[1]->matrix_rows_ != first.matrix_rows_)) {
            return false;
        }
        result.basic_type_ = first.basic_type_;
        if (shape != Shape::MATRIX_DETERMINANT) {
            result.vector_size_ = 0;
            result.matrix_cols_ =
                shape == Shape::MATRIX_TRANSPOSE ? first.matrix_rows_ : first.matrix_cols_;
            result.matrix_rows_ =
                shape == Shape::MATRIX_TRANSPOSE ? first.matrix_cols_ : first.matrix_rows_;
        }
        return true;
    }

    const auto width = first.vector_size_;
    if (width == 0 || width > 4 || !Value(first, basic, width)) {
        return false;
    }

    const bool real    = half || basic == B::EbtFloat || (builtin.double_ && basic == B::EbtDouble);
    const bool integer = basic >= B::EbtInt8 && basic <= B::EbtUint64;
    const auto signed_integer = basic == B::EbtUint8    ? B::EbtInt8
                                : basic == B::EbtUint16 ? B::EbtInt16
                                : basic == B::EbtUint   ? B::EbtInt
                                : basic == B::EbtUint64 ? B::EbtInt64
                                                        : basic;
    const auto same           = [&](unsigned i) { return Value(*args[i], basic, width); };
    const auto scalar         = [&](unsigned i) { return Value(*args[i], basic, 1); };
    const auto bounds         = [&] {
        return args[2] == nullptr ? same(1) || scalar(1)
                                          : (same(1) && same(2)) || (scalar(1) && scalar(2));
    };

    result.basic_type_  = basic;
    result.vector_size_ = width;
    switch (shape) {
    case Shape::REAL:           return real;
    case Shape::SIGNED:         return real || (integer && basic == signed_integer);
    case Shape::BOOLEAN:        return basic == B::EbtBool && width > 1;
    case Shape::BOOLEAN_REDUCE: result.vector_size_ = 1; return basic == B::EbtBool && width > 1;
    case Shape::VECTOR_EQUALITY:
        result.basic_type_ = B::EbtBool;
        return width > 1 && (real || integer || basic == B::EbtBool) && same(1);
    case Shape::VECTOR_ORDER:
        result.basic_type_ = B::EbtBool;
        return width > 1 && (real || integer) && same(1);
    case Shape::CLASSIFY:      result.basic_type_ = B::EbtBool; return real;
    case Shape::FLOAT_TO_INT:  result.basic_type_ = B::EbtInt; return basic == B::EbtFloat;
    case Shape::FLOAT_TO_UINT: result.basic_type_ = B::EbtUint; return basic == B::EbtFloat;
    case Shape::INT_TO_FLOAT:  result.basic_type_ = B::EbtFloat; return basic == B::EbtInt;
    case Shape::UINT_TO_FLOAT: result.basic_type_ = B::EbtFloat; return basic == B::EbtUint;
    case Shape::PACK2:
    case Shape::PACK4:
        result.basic_type_  = B::EbtUint;
        result.vector_size_ = 1;
        return basic == B::EbtFloat && width == (shape == Shape::PACK2 ? 2 : 4);
    case Shape::UNPACK2:
    case Shape::UNPACK4:
        result.basic_type_  = B::EbtFloat;
        result.vector_size_ = shape == Shape::UNPACK2 ? 2 : 4;
        return basic == B::EbtUint && width == 1;
    case Shape::REAL_PAIR:        return real && same(1) && (args[2] == nullptr || same(2));
    case Shape::FRACTIONAL_PARTS: return real && same(1);
    case Shape::EXPONENT:
        return real &&
               (Value(*args[1], B::EbtInt, width) || (half && Value(*args[1], B::EbtInt16, width)));
    case Shape::PACK_DOUBLE:
        result.basic_type_  = B::EbtDouble;
        result.vector_size_ = 1;
        return Value(first, B::EbtUint, 2);
    case Shape::UNPACK_DOUBLE:
        result.basic_type_  = B::EbtUint;
        result.vector_size_ = 2;
        return Value(first, B::EbtDouble, 1);
    case Shape::CENTROID_INTERPOLATION: return real;
    case Shape::SAMPLE_INTERPOLATION:   return real && Value(*args[1], B::EbtInt, 1);
    case Shape::OFFSET_INTERPOLATION:   return real && Value(*args[1], half ? basic : B::EbtFloat, 2);
    case Shape::INT_CARRY:              return basic == B::EbtUint && same(1) && same(2);
    case Shape::INT_EXTENDED:
        result = {};
        return basic == (builtin.op_ == O::EOpIMulExtended ? B::EbtInt : B::EbtUint) && same(1) &&
               same(2) && same(3);
    case Shape::BIT_QUERY:   result.basic_type_ = signed_integer; return integer;
    case Shape::BIT_REVERSE: return basic == B::EbtInt || basic == B::EbtUint;
    case Shape::BIT_EXTRACT:
        return integer && signed_integer != B::EbtInt64 && Value(*args[1], signed_integer, 1) &&
               Value(*args[2], signed_integer, 1);
    case Shape::BIT_INSERT:
        return integer && signed_integer != B::EbtInt64 && same(1) &&
               Value(*args[2], signed_integer, 1) && Value(*args[3], signed_integer, 1);
    case Shape::NUMERIC_BOUNDS: return (real || integer) && bounds();
    case Shape::REAL_BOUNDS:    return real && bounds();
    case Shape::STEP:
        result.vector_size_ = args[1]->vector_size_;
        return real && (width == 1 || width == result.vector_size_) &&
               Value(*args[1], basic, result.vector_size_);
    case Shape::SMOOTH_STEP:
        result.vector_size_ = args[2]->vector_size_;
        return real && (width == 1 || width == result.vector_size_) && same(1) &&
               Value(*args[2], basic, result.vector_size_);
    case Shape::MIX:
        return same(1) && ((real && (same(2) || scalar(2))) ||
                           (Value(*args[2], B::EbtBool, width) &&
                            ((real && version >= (essl ? 300 : 130)) ||
                             ((integer || basic == B::EbtBool) && version >= (essl ? 300 : 150)))));
    case Shape::LENGTH:   result.vector_size_ = 1; return real;
    case Shape::DISTANCE:
    case Shape::DOT:      result.vector_size_ = 1; return real && same(1);
    case Shape::CROSS:    return real && width == 3 && same(1);
    case Shape::REFRACT:  return real && same(1) && scalar(2);
    case Shape::OUTER_PRODUCT:
        if ((!real && basic != B::EbtDouble) || width < 2 || args[1]->vector_size_ < 2 ||
            args[1]->vector_size_ > 4 || !Value(*args[1], basic, args[1]->vector_size_)) {
            return false;
        }
        result.vector_size_ = 0;
        result.matrix_cols_ = args[1]->vector_size_;
        result.matrix_rows_ = width;
        return true;
    default: return false;
    }
}

/**
 * @brief Identifies the input positions that share the overload's numeric component type.
 * @param shape Overload family.
 * @return Bit mask of positions that may use the common type after conversion.
 */
unsigned NumericArguments(Shape shape) noexcept {
    switch (shape) {
    case Shape::REAL:
    case Shape::SIGNED:
    case Shape::CLASSIFY:
    case Shape::LENGTH:
    case Shape::EXPONENT:
    case Shape::FRACTIONAL_PARTS:
    case Shape::PACK_DOUBLE:       return 1;
    case Shape::VECTOR_EQUALITY:
    case Shape::VECTOR_ORDER:
    case Shape::DISTANCE:
    case Shape::DOT:
    case Shape::CROSS:
    case Shape::OUTER_PRODUCT:
    case Shape::MATRIX_COMPONENTS:
    case Shape::BIT_INSERT:
    case Shape::STEP:              return 3;
    case Shape::REAL_PAIR:
    case Shape::NUMERIC_BOUNDS:
    case Shape::REAL_BOUNDS:
    case Shape::REFRACT:
    case Shape::SMOOTH_STEP:
    case Shape::MIX:               return 7;
    default:                       return 0;
    }
}

}

/**
 * @brief Resolves typed extension overloads by component width, signedness and arity.
 * @param call Parsed call receiving the extension operator and return type.
 * @param first First source argument.
 * @param extensions Extensions in effect at the call.
 * @return Whether the call matched a supported extension signature.
 */
bool ParserState::ResolveNumericExtensionBuiltin(
    IrAggregate&     call,
    const IrNode&    first,
    ParserExtensions extensions) {
    const auto& name  = call.name_;
    const auto& left  = static_cast<const IrTyped&>(*first.GetTarget()).type_;
    const auto* next  = first.GetSibling();
    const auto  width = left.vector_size_;
    const auto  basic = left.basic_type_;
    if ((extensions & EXT_EXPECT_ASSUME) != 0 && language_version_ >= (essl_ ? 310 : 140)) {
        if (name == "assumeEXT" && next == nullptr && Value(left, B::EbtBool, 1)) {
            call.op_               = O::EOpAssumeEXT;
            call.type_.basic_type_ = B::EbtVoid;
            return true;
        }
        if (name == "expectEXT" && next != nullptr && next->GetSibling() == nullptr && width >= 1 &&
            width <= 4 && Value(left, basic, width)) {
            const auto& right        = static_cast<const IrTyped&>(*next->GetTarget()).type_;
            const auto  other        = right.basic_type_;
            const bool  integer_pair = basic >= B::EbtInt8 && basic <= B::EbtUint64 &&
                                      other >= B::EbtInt8 && other <= B::EbtUint64;
            if (Value(right, other, width) &&
                (integer_pair || (basic == B::EbtBool && other == B::EbtBool))) {
                auto result = basic;
                if (basic != other) {
                    if (CanPromoteNumeric(basic, other, extensions)) {
                        result = other;
                    } else if (!CanPromoteNumeric(other, basic, extensions)) {
                        return false;
                    }
                    const B types[] = {result, result};
                    ConvertCallArguments(call, types, 2, extensions);
                }
                call.op_                = O::EOpExpectEXT;
                call.type_.basic_type_  = result;
                call.type_.vector_size_ = width;
                return true;
            }
        }
    }

    if ((extensions & EXT_INTEGER_DOT_PRODUCT) == 0 || language_version_ < (essl_ ? 300 : 450) ||
        next == nullptr) {
        return false;
    }
    const bool packed      = name == "dotPacked4x8EXT" || name == "dotPacked4x8AccSatEXT";
    const bool accumulates = name == "dotAccSatEXT" || name == "dotPacked4x8AccSatEXT";
    if ((!packed && !accumulates && name != "dotEXT") ||
        (packed ? width != 1 : width < 2 || width > 4) || !Value(left, basic, width)) {
        return false;
    }
    const auto& right = static_cast<const IrTyped&>(*next->GetTarget()).type_;
    const auto  pair  = [](B component) {
        switch (component) {
        case B::EbtInt8:
        case B::EbtUint8:  return B::EbtInt8;
        case B::EbtInt16:
        case B::EbtUint16: return B::EbtInt16;
        case B::EbtInt:
        case B::EbtUint:   return B::EbtInt;
        case B::EbtInt64:
        case B::EbtUint64: return B::EbtInt64;
        default:           return B::EbtVoid;
        }
    };
    const auto signed_type = pair(basic);
    if (signed_type == B::EbtVoid || (packed && signed_type != B::EbtInt) ||
        pair(right.basic_type_) != signed_type || !Value(right, right.basic_type_, width)) {
        return false;
    }

    const bool  is_unsigned = basic != signed_type && right.basic_type_ != signed_type;
    const auto  result = signed_type == B::EbtInt64 ? (is_unsigned ? B::EbtUint64 : B::EbtInt64)
                                                    : (is_unsigned ? B::EbtUint : B::EbtInt);
    const auto* accumulator = next->GetSibling();
    if (accumulates) {
        if (accumulator == nullptr || accumulator->GetSibling() != nullptr) {
            return false;
        }
        const auto& type = static_cast<const IrTyped&>(*accumulator->GetTarget()).type_;
        if (!Value(type, type.basic_type_, 1) ||
            (type.basic_type_ != result &&
             !CanPromoteNumeric(type.basic_type_, result, extensions))) {
            return false;
        }
        if (type.basic_type_ != result) {
            const B types[] = {basic, right.basic_type_, result};
            ConvertCallArguments(call, types, 3, extensions);
        }
    } else if (accumulator != nullptr) {
        return false;
    }

    if (packed) {
        call.op_ = accumulates ? O::EOpDotPackedAccSatEXT : O::EOpDotPackedEXT;
    } else {
        call.op_ = accumulates ? O::EOpDotAccSatEXT : O::EOpDot;
    }
    call.type_.basic_type_ = result;
    return true;
}

/**
 * @brief Finds an exact built-in overload before trying compatible promoted input types.
 * @param call Unresolved source call.
 * @param extensions Numeric extensions in scope at the call site.
 */
void ParserState::ResolveBuiltinCall(IrAggregate& call, ParserExtensions extensions) {
    auto* argument = call.GetChild()->GetSibling();
    using Stage    = IrShaderStage;
    if ((extensions & EXT_SHADER_TILE_IMAGE) != 0 && target_ >= GLSL_TARGET_VULKAN_1_0 &&
        stage_ == Stage::EShLangFragment && ResolveTileImageBuiltin(call, argument, extensions)) {
        return;
    }
    if ((extensions & EXT_DEBUG_PRINTF) != 0 && call.name_ == "debugPrintfEXT") {
        // Debug output retains the full variadic argument sequence, including the format.
        call.op_               = O::EOpDebugPrintf;
        call.type_.basic_type_ = B::EbtVoid;
        return;
    }
    if (argument == nullptr) {
        if (ResolveMemoryBuiltin(call, nullptr, extensions) ||
            ResolveSubgroupBuiltin(call, nullptr, extensions) ||
            ResolveRayBuiltin(call, extensions)) {
            return;
        }
        if (stage_ == Stage::EShLangFragment &&
            (extensions & EXT_DEMOTE_TO_HELPER_INVOCATION) != 0 &&
            call.name_ == "helperInvocationEXT") {
            call.op_               = O::EOpIsHelperInvocation;
            call.type_.basic_type_ = B::EbtBool;
        } else if (
            stage_ == Stage::EShLangFragment && (extensions & ARB_FRAGMENT_SHADER_INTERLOCK) != 0 &&
            (call.name_ == "beginInvocationInterlockARB" ||
             call.name_ == "endInvocationInterlockARB")) {
            call.op_ = call.name_ == "beginInvocationInterlockARB" ? O::EOpBeginInvocationInterlock
                                                                   : O::EOpEndInvocationInterlock;
            call.type_.basic_type_ = B::EbtVoid;
        } else if (stage_ == Stage::EShLangGeometry && call.name_ == "EmitVertex") {
            call.op_               = O::EOpEmitVertex;
            call.type_.basic_type_ = B::EbtVoid;
        } else if (stage_ == Stage::EShLangGeometry && call.name_ == "EndPrimitive") {
            call.op_               = O::EOpEndPrimitive;
            call.type_.basic_type_ = B::EbtVoid;
        } else if (
            stage_ == Stage::EShLangVertex && legacy_desktop_ && call.name_ == "ftransform") {
            call.op_                = O::EOpFtransform;
            call.type_.basic_type_  = B::EbtFloat;
            call.type_.vector_size_ = 4;
        }
        return;
    }

    const auto& first_type = static_cast<const IrTyped&>(*argument).type_;
    if ((extensions & EXT_MESH_SHADER) != 0 && ResolveMeshBuiltin(call, *argument, extensions)) {
        return;
    }
    if (first_type.coopvec_nv_ && ResolveCooperativeVectorBuiltin(call, *argument, extensions)) {
        return;
    }
    if (first_type.tensor_rank_arm_ != 0 && ResolveTensorBuiltin(call, *argument, extensions)) {
        return;
    }
    if ((first_type.coopmat_khr_ || first_type.coopmat_nv_) &&
        ResolveCooperativeBuiltin(call, *argument, extensions)) {
        return;
    }
    if (stage_ == Stage::EShLangGeometry && !essl_ && language_version_ >= 150 &&
        (call.name_ == "EmitStreamVertex" || call.name_ == "EndStreamPrimitive") &&
        argument->GetSibling() == nullptr && Value(first_type, B::EbtInt, 1)) {
        call.op_ =
            call.name_ == "EmitStreamVertex" ? O::EOpEmitStreamVertex : O::EOpEndStreamPrimitive;
        call.type_.basic_type_ = B::EbtVoid;
        return;
    }
    if (first_type.basic_type_ == B::EbtSampler) {
        /*
         * The two-argument texture overload takes floating-point coordinates.
         * Promote the last argument only when the active profile permits it.
         * Integer texelFetch coordinates and extra bias operands stay untouched.
         */
        auto* coordinates = argument->GetSibling();
        if ((call.name_ == "texture" || call.name_ == "texture2D") &&
            first_type.sampler_.combined_ && !first_type.sampler_.image_ && coordinates &&
            !coordinates->GetSibling()) {
            auto*      operand = static_cast<IrTyped*>(coordinates->GetTarget());
            const auto basic   = operand->type_.basic_type_;
            if ((basic == B::EbtInt || basic == B::EbtUint) &&
                CanPromoteNumeric(basic, B::EbtFloat, extensions)) {
                if (!call.RemoveChild(*coordinates)) {
                    Fail("Missing texture coordinate argument");
                }
                Attach(call, ConvertNumeric(*operand, B::EbtFloat, extensions));
            }
        }
        if ((!first_type.sampler_.image_ && ResolveTextureBuiltin(call, *argument, extensions)) ||
            ((extensions & (NV_SHADER_TEXTURE_FOOTPRINT | AMD_SHADER_FRAGMENT_MASK)) != 0 &&
             ResolveExtendedTextureBuiltin(call, *argument, extensions))) {
            return;
        }
    }

    const auto* first = std::lower_bound(
        std::begin(kBuiltins),
        std::end(kBuiltins),
        call.name_,
        [](const Builtin& builtin, std::string_view name) { return builtin.name_ < name; });
    if (first == std::end(kBuiltins) || first->name_ != call.name_) {
        // Desktop source compilation exposes four noise result widths over the same
        // float and vector argument overloads.
        if (!essl_ && target_ == GLSL_TARGET_SOURCE && call.name_.size() == 6 &&
            call.name_.compare(0, 5, "noise") == 0 && call.name_[5] >= '1' &&
            call.name_[5] <= '4' && argument->GetSibling() == nullptr) {
            const auto basic = first_type.basic_type_;
            if (first_type.vector_size_ >= 1 && first_type.vector_size_ <= 4 &&
                Value(first_type, basic, first_type.vector_size_) &&
                (basic == B::EbtFloat || CanPromoteNumeric(basic, B::EbtFloat, extensions))) {
                const B type = B::EbtFloat;
                if (basic != type) {
                    ConvertCallArguments(call, &type, 1, extensions);
                }
                call.op_                = O::EOpNoise;
                call.type_.basic_type_  = type;
                call.type_.vector_size_ = static_cast<unsigned>(call.name_[5] - '0');
                return;
            }
        }
        if (stage_ == Stage::EShLangMesh && call.name_ == "writePackedPrimitiveIndices4x8NV") {
            const auto* packed = argument->GetSibling();
            if (packed != nullptr && packed->GetSibling() == nullptr) {
                const auto& payload       = static_cast<const IrTyped&>(*packed->GetTarget()).type_;
                const auto  index_type    = first_type.basic_type_;
                const auto  payload_type  = payload.basic_type_;
                const bool  index_matches = Value(first_type, index_type, 1) &&
                                           (index_type == B::EbtUint ||
                                            CanPromoteNumeric(index_type, B::EbtUint, extensions));
                const bool payload_matches =
                    Value(payload, payload_type, 1) &&
                    (payload_type == B::EbtUint ||
                     CanPromoteNumeric(payload_type, B::EbtUint, extensions));
                if (index_matches && payload_matches) {
                    if (index_type != B::EbtUint || payload_type != B::EbtUint) {
                        const B types[] = {B::EbtUint, B::EbtUint};
                        ConvertCallArguments(call, types, 2, extensions);
                    }
                    call.op_               = O::EOpWritePackedPrimitiveIndices4x8NV;
                    call.type_.basic_type_ = B::EbtVoid;
                    return;
                }
            }
        }
        if (ResolveNumericExtensionBuiltin(call, *argument, extensions) ||
            ResolveBitPackingBuiltin(call, *argument, extensions) ||
            ResolveMemoryBuiltin(call, argument, extensions) ||
            ResolveSubgroupBuiltin(call, argument, extensions) ||
            ResolveRayBuiltin(call, extensions)) {
            return;
        }
        /*
         * Match the reference compiler's compatibility window for legacy
         * sampling functions without relaxing unrelated core declarations.
         */
        if (legacy_desktop_ || (essl_ && language_version_ == 100) ||
            (!essl_ && target_ == GLSL_TARGET_SOURCE && language_version_ <= 410)) {
            ResolveLegacyTexture(call, *argument, false);
        } else if (!essl_ && (extensions & EXT_TEXTURE_ARRAY) != 0) {
            ResolveLegacyTexture(call, *argument, true);
        }
        return;
    }

    if (first->op_ >= O::EOpDPdx && first->op_ <= O::EOpFwidthCoarse) {
        const bool advanced = first->op_ >= O::EOpDPdxFine;
        const bool compute  = (stage_ == Stage::EShLangCompute || stage_ == Stage::EShLangMesh ||
                              stage_ == Stage::EShLangTask) &&
                             (extensions & COMPUTE_DERIVATIVES);
        if ((!compute && stage_ != Stage::EShLangFragment) ||
            (advanced &&
             (essl_ || (language_version_ < 450 && !(extensions & ARB_DERIVATIVE_CONTROL))))) {
            return;
        }
    }
    const IrType* args[4] = {};
    unsigned      count   = 0;
    for (; argument != nullptr && count < std::size(args); argument = argument->GetSibling()) {
        args[count++] = &static_cast<const IrTyped&>(*argument).type_;
    }

    if (argument != nullptr) {
        return;
    }

    const bool half_available = language_version_ >= (essl_ ? 310 : 450);
    const bool early_half_comparisons =
        !half_available && args[0]->basic_type_ == B::EbtFloat16 && !essl_ &&
        language_version_ >= 150 &&
        (extensions & (AMD_GPU_SHADER_HALF_FLOAT | NV_GPU_SHADER5)) != 0;
    for (auto* match = first; match != std::end(kBuiltins) && match->name_ == call.name_; ++match) {
        const bool half_comparison =
            early_half_comparisons &&
            (match->shape_ == Shape::VECTOR_EQUALITY || match->shape_ == Shape::VECTOR_ORDER);
        IrType result;
        if (match->count_ == count && MatchBuiltin(
                                          *match,
                                          args,
                                          result,
                                          half_available || half_comparison,
                                          language_version_,
                                          essl_)) {
            call.op_   = match->op_;
            call.type_ = result;
            return;
        }
    }

    if (essl_ ? language_version_ < 310 ||
                    (extensions & (ESSL_IMPLICIT_CONVERSIONS | EXPLICIT_TYPES)) == 0
              : language_version_ < 120) {
        return;
    }

    // Exact matches above leave the argument list untouched. Build trial types only when the
    // candidate can accept an implicit conversion. Keep out parameters and selectors intact.
    for (auto* match = first; match != std::end(kBuiltins) && match->name_ == call.name_; ++match) {
        const auto positions = NumericArguments(match->shape_);
        if (match->count_ != count || positions == 0) {
            continue;
        }
        for (const auto target : {B::EbtUint, B::EbtFloat, B::EbtDouble}) {
            std::optional<IrType> converted[4];
            const IrType*         trial[4] = {};
            unsigned              changes  = 0;
            for (unsigned i = 0; i < count; ++i) {
                trial[i] = args[i];
                if ((positions & (1u << i)) != 0 && args[i]->basic_type_ != target &&
                    CanPromoteNumeric(args[i]->basic_type_, target, extensions)) {
                    converted[i].emplace(*args[i]).basic_type_ = target;
                    trial[i]                                   = &*converted[i];
                    changes |= 1u << i;
                }
            }

            IrType result;
            if (changes == 0 ||
                !MatchBuiltin(*match, trial, result, half_available, language_version_, essl_)) {
                continue;
            }

            IrBasicType types[4];
            for (unsigned i = 0; i < count; ++i) {
                types[i] = trial[i]->basic_type_;
            }
            ConvertCallArguments(call, types, count, extensions);
            call.op_   = match->op_;
            call.type_ = result;
            return;
        }
    }
}

}
