/**
 * @file math.cc
 * @brief Lower scalar expressions to typed graph operations.
 */

#include "math.h"

#include "array-access.h"
#include "float64-access.h"
#include "integer-access.h"
#include "linear-access.h"
#include "query.h"

#include "../ir/recording.h"

namespace XOS::Parallix {

/**
 * @brief Record a binary32 or binary64 product and sum with a single rounding.
 * @param a Multiplicand.
 * @param b Multiplier.
 * @param addend Summand added to the exact product.
 * @return A fused scalar expression.
 * @throws std::logic_error For invalid types or recording scope.
 */
Value Fma(Value a, Value b, Value addend) {
    return Detail::Emit(Op::FMA, {a, b, addend});
}

/**
 * @brief Read the current logical thread index.
 * @return A u32 node.
 * @throws std::logic_error For an invalid scope, type or operation.
 */
Value Tid() {
    return Detail::Emit(Op::TID, {});
}

/**
 * @brief Read the dynamic dispatch size.
 * @return A u32 node.
 * @throws std::logic_error For an invalid scope, type or operation.
 */
Value Count() {
    return Detail::Emit(Op::COUNT, {});
}

/**
 * @brief Record a floating literal.
 * @param value Source operand.
 * @return An f32 node.
 * @throws std::logic_error For an invalid scope, type or operation.
 */
Value Constant(float value) {
    return Detail::Literal(value);
}

/**
 * @brief Convert a binary16, bfloat16, binary64 or integer scalar to binary32.
 * @param value Source operand.
 * @return An f32 node.
 * @throws std::logic_error For an invalid scope, type or operation.
 */
Value Float(Value value) {
    return Detail::Emit(Op::CAST, {value});
}

/**
 * @brief Compute an absolute value.
 * @param value Source operand.
 * @return An expression with the input data type.
 * @throws std::logic_error For an invalid scope, type or operation.
 */
Value Abs(Value value) {
    return Detail::Emit(Op::ABS, {value});
}

/**
 * @brief Compute a square root.
 * @param value Source operand.
 * @return A scalar node in the input precision.
 * @throws std::logic_error For an invalid scope, type or operation.
 */
Value Sqrt(Value value) {
    return Detail::Emit(Op::SQRT, {value});
}

/**
 * @brief Compute the sine in radians.
 * @param value Source operand.
 * @return A scalar node in the input precision.
 * @throws std::logic_error For an invalid scope, type or operation.
 */
Value Sin(Value value) {
    return Detail::Emit(Op::SIN, {value});
}

/**
 * @brief Compute the cosine in radians.
 * @param value Source operand.
 * @return A scalar node in the input precision.
 * @throws std::logic_error For an invalid scope, type or operation.
 */
Value Cos(Value value) {
    return Detail::Emit(Op::COS, {value});
}

namespace {

/**
 * @brief Convert a literal to the precision of a binary32 or binary64 expression.
 * @param model Other operand.
 * @param literal Preserve double precision until the expression type is known.
 * @return Scalar literal node.
 * @throws std::logic_error For invalid scope or unsupported binary32 constants.
 */
Value LiteralLike(Value model, double literal) {
    if (Detail::IsLinear(model)) {
        model = Detail::ReadLinear(model)->elements_.front();
    }
    return Detail::IsFloat64(model) ? Float64(literal) : Constant(static_cast<float>(literal));
}

}  // namespace

namespace Detail {

/**
 * @brief Apply the native sign operation inside aggregate math and adjoint implementations.
 * @param value Component or intermediate used by a native routine.
 * @return Negated value with the IEEE sign bit toggled for f32, including both zeros.
 * @throws std::logic_error For an invalid scope, type or operation.
 */
Value NativeNegate(Value value) {
    return Detail::Emit(Op::NEG, {value});
}

}  // namespace Detail

/**
 * @brief Negate a scalar by subtracting from positive zero, or flip aggregate component signs.
 * @param value Source operand.
 * @return An expression with the input data type.
 * @throws std::logic_error For an invalid scope, type or operation.
 */
Value operator-(Value value) {
    /*
     * Scalar Warp negation is subtraction from positive zero. An IEEE
     * sign flip differs on both zero and NaN, including CAS operands.
     */
    auto& graph = Detail::Recording::Current();
    if (Detail::IsFloat64(value)) {
        return Float64(0) - value;
    }
    if (!graph.IsObject(value) && graph.Resolve(value).type_ == "f32") {
        return Constant(0) - value;
    }
    return Detail::NativeNegate(value);
}

/**
 * @brief Create initialized thread-local storage.
 * @param value Source operand.
 * @return A mutable local handle.
 * @throws std::logic_error For an invalid scope, type or operation.
 */
Value Local(Value value) {
    return Detail::Emit(Op::LOCAL, {value});
}

/**
 * @brief Record the sum of two values.
 * @param left Left operand.
 * @param right Right operand.
 * @return An expression with the input data type.
 * @throws std::logic_error For an invalid scope, type or operation.
 */
Value operator+(Value left, Value right) {
    return Detail::Emit(Op::ADD, {left, right});
}

/**
 * @brief Record the sum of two values.
 * @param left Left operand.
 * @param right Right operand.
 * @return A result in the expression precision.
 * @throws std::logic_error For an invalid scope, type or operation.
 */
Value operator+(Value left, double right) {
    return operator+(left, LiteralLike(left, right));
}

/**
 * @brief Record the sum of two values.
 * @param left Left operand.
 * @param right Right operand.
 * @return A result in the expression precision.
 * @throws std::logic_error For an invalid scope, type or operation.
 */
Value operator+(double left, Value right) {
    return operator+(LiteralLike(right, left), right);
}

/**
 * @brief Record the ordered difference.
 * @param left Left operand.
 * @param right Right operand.
 * @return An expression with the input data type.
 * @throws std::logic_error For an invalid scope, type or operation.
 */
Value operator-(Value left, Value right) {
    return Detail::Emit(Op::SUB, {left, right});
}

/**
 * @brief Record the ordered difference.
 * @param left Left operand.
 * @param right Right operand.
 * @return A result in the expression precision.
 * @throws std::logic_error For an invalid scope, type or operation.
 */
Value operator-(Value left, double right) {
    return operator-(left, LiteralLike(left, right));
}

/**
 * @brief Record the ordered difference.
 * @param left Left operand.
 * @param right Right operand.
 * @return A result in the expression precision.
 * @throws std::logic_error For an invalid scope, type or operation.
 */
Value operator-(double left, Value right) {
    return operator-(LiteralLike(right, left), right);
}

/**
 * @brief Record the product of two values.
 * @param left Left operand.
 * @param right Right operand.
 * @return An expression with the input data type.
 * @throws std::logic_error For an invalid scope, type or operation.
 */
Value operator*(Value left, Value right) {
    return Detail::Emit(Op::MUL, {left, right});
}

/**
 * @brief Record the product of two values.
 * @param left Left operand.
 * @param right Right operand.
 * @return A result in the expression precision.
 * @throws std::logic_error For an invalid scope, type or operation.
 */
Value operator*(Value left, double right) {
    return operator*(left, LiteralLike(left, right));
}

/**
 * @brief Record the product of two values.
 * @param left Left operand.
 * @param right Right operand.
 * @return A result in the expression precision.
 * @throws std::logic_error For an invalid scope, type or operation.
 */
Value operator*(double left, Value right) {
    return operator*(LiteralLike(right, left), right);
}

/**
 * @brief Record the floating quotient.
 * @param left Left operand.
 * @param right Right operand.
 * @return An expression with the input data type.
 * @throws std::logic_error For an invalid scope, type or operation.
 */
Value operator/(Value left, Value right) {
    return Detail::Emit(Op::DIV, {left, right});
}

/**
 * @brief Record the floating quotient.
 * @param left Left operand.
 * @param right Right operand.
 * @return A result in the expression precision.
 * @throws std::logic_error For an invalid scope, type or operation.
 */
Value operator/(Value left, double right) {
    return operator/(left, LiteralLike(left, right));
}

/**
 * @brief Record the floating quotient.
 * @param left Left operand.
 * @param right Right operand.
 * @return A result in the expression precision.
 * @throws std::logic_error For an invalid scope, type or operation.
 */
Value operator/(double left, Value right) {
    return operator/(LiteralLike(right, left), right);
}

/**
 * @brief Record the smaller operand.
 * @param left Left operand.
 * @param right Right operand.
 * @return An expression with the input data type.
 * @throws std::logic_error For an invalid scope, type or operation.
 */
Value Min(Value left, Value right) {
    return Detail::Emit(Op::MIN, {left, right});
}

/**
 * @brief Record the smaller operand.
 * @param left Left operand.
 * @param right Right operand.
 * @return A result in the expression precision.
 * @throws std::logic_error For an invalid scope, type or operation.
 */
Value Min(Value left, double right) {
    return Min(left, LiteralLike(left, right));
}

/**
 * @brief Record the smaller operand.
 * @param left Left operand.
 * @param right Right operand.
 * @return A result in the expression precision.
 * @throws std::logic_error For an invalid scope, type or operation.
 */
Value Min(double left, Value right) {
    return Min(LiteralLike(right, left), right);
}

/**
 * @brief Record the larger operand.
 * @param left Left operand.
 * @param right Right operand.
 * @return An expression with the input data type.
 * @throws std::logic_error For an invalid scope, type or operation.
 */
Value Max(Value left, Value right) {
    return Detail::Emit(Op::MAX, {left, right});
}

/**
 * @brief Record the larger operand.
 * @param left Left operand.
 * @param right Right operand.
 * @return A result in the expression precision.
 * @throws std::logic_error For an invalid scope, type or operation.
 */
Value Max(Value left, double right) {
    return Max(left, LiteralLike(left, right));
}

/**
 * @brief Record the larger operand.
 * @param left Left operand.
 * @param right Right operand.
 * @return A result in the expression precision.
 * @throws std::logic_error For an invalid scope, type or operation.
 */
Value Max(double left, Value right) {
    return Max(LiteralLike(right, left), right);
}

/**
 * @brief Record the ordered less-than comparison.
 * @param left Left operand.
 * @param right Right operand.
 * @return A predicate node.
 * @throws std::logic_error For an invalid scope, type or operation.
 */
Value operator<(Value left, Value right) {
    return Detail::Emit(Op::LT, {left, right});
}

/**
 * @brief Record the ordered less-than comparison.
 * @param left Left operand.
 * @param right Right operand.
 * @return A predicate node.
 * @throws std::logic_error For an invalid scope, type or operation.
 */
Value operator<(Value left, double right) {
    return operator<(left, LiteralLike(left, right));
}

/**
 * @brief Record the ordered less-than comparison.
 * @param left Left operand.
 * @param right Right operand.
 * @return A predicate node.
 * @throws std::logic_error For an invalid scope, type or operation.
 */
Value operator<(double left, Value right) {
    return operator<(LiteralLike(right, left), right);
}

/**
 * @brief Record the ordered less-than-or-equal comparison.
 * @param left Left operand.
 * @param right Right operand.
 * @return A predicate node.
 * @throws std::logic_error For an invalid scope, type or operation.
 */
Value operator<=(Value left, Value right) {
    return Detail::Emit(Op::LE, {left, right});
}

/**
 * @brief Record the ordered less-than-or-equal comparison.
 * @param left Left operand.
 * @param right Right operand.
 * @return A predicate node.
 * @throws std::logic_error For an invalid scope, type or operation.
 */
Value operator<=(Value left, double right) {
    return operator<=(left, LiteralLike(left, right));
}

/**
 * @brief Record the ordered less-than-or-equal comparison.
 * @param left Left operand.
 * @param right Right operand.
 * @return A predicate node.
 * @throws std::logic_error For an invalid scope, type or operation.
 */
Value operator<=(double left, Value right) {
    return operator<=(LiteralLike(right, left), right);
}

/**
 * @brief Negate a predicate, integer or array presence test.
 * @param value Boolean, integer or array in the current scope.
 * @return True for false, zero or an absent array.
 * @throws std::logic_error For an invalid type or scope.
 */
Value operator!(Value value) {
    const auto condition = Detail::IsInteger(value) ? Detail::IntegerTruth(value) : value;
    return Select(condition, UInt(1), UInt(0)) < UInt(1);
}

/**
 * @brief Select between two already evaluated operands.
 * @param condition Boolean predicate or array whose storage is present.
 * @param yes Value when true.
 * @param no Value when false.
 * @return A typed expression or an independent snapshot of two compatible query handles.
 * @throws std::logic_error For an invalid scope, type or operation.
 */
Value Select(Value condition, Value yes, Value no) {
    /*
     * Retained cursors own mutable traversal state. Snapshot the selected
     * position before either source can advance, just like typed queries.
     */
    auto&      graph     = Detail::Recording::Current();
    const auto predicate = Detail::ArrayCondition(condition);
    if (graph.Holds<BvhQuery>(yes) || graph.Holds<BvhQuery>(no)) {
        const auto query =
            Select(predicate, graph.Recall<BvhQuery>(yes), graph.Recall<BvhQuery>(no));
        return graph.Keep(query, query.cursor_);
    }
    return Detail::Emit(Op::SELECT, {predicate, yes, no});
}

}  // namespace XOS::Parallix
