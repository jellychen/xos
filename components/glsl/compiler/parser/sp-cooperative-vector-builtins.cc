/**
 * @file sp-cooperative-vector-builtins.cc
 * @brief Resolves NV cooperative vector operations without allocating argument storage.
 */

#include "sp-state.h"
#include <array>
#include <initializer_list>
#include <tuple>

namespace GLSL {

namespace {

using B = IrBasicType;
using O = IrOperatorKind;

/**
 * @brief Operand types shared by the cooperative vector memory operations.
 */
enum class Operand {
    VECTOR,
    SCALAR_ARRAY,
    VECTOR_ARRAY,
    INT,
    UINT,
    BOOL,
};

using T = Operand;

/**
 * @brief Prototype with ordered operands and an optional vector result destination.
 */
struct VectorMemoryBuiltin {
    /**
     * @brief Exact source identifier.
     */
    std::string_view name_;

    /**
     * @brief Semantic operation emitted for the call.
     */
    O op_;

    /**
     * @brief Formal operand shapes, including any explicit destination.
     */
    std::initializer_list<T> operands_;

    /**
     * @brief Whether the operation writes its first vector argument.
     */
    bool writes_vector_;
};

constexpr VectorMemoryBuiltin kMemoryBuiltins[] = {
    {                  "coopVecLoadNV",O::EOpCooperativeVectorLoadNV,{T::VECTOR, T::VECTOR_ARRAY, T::UINT},true     },
    {                 "coopVecStoreNV",
     O::EOpCooperativeVectorStoreNV,
     {T::VECTOR, T::VECTOR_ARRAY, T::UINT},
     false},
    {                "coopVecMatMulNV",
     O::EOpCooperativeVectorMatMulNV,
     {T::VECTOR,
     T::VECTOR,
     T::INT,
     T::SCALAR_ARRAY,
     T::UINT,
     T::INT,
     T::UINT,
     T::UINT,
     T::INT,
     T::BOOL,
     T::UINT},
     true },
    {             "coopVecMatMulAddNV",
     O::EOpCooperativeVectorMatMulAddNV,
     {T::VECTOR,
     T::VECTOR,
     T::INT,
     T::SCALAR_ARRAY,
     T::UINT,
     T::INT,
     T::SCALAR_ARRAY,
     T::UINT,
     T::INT,
     T::UINT,
     T::UINT,
     T::INT,
     T::BOOL,
     T::UINT},
     true },
    {"coopVecOuterProductAccumulateNV",
     O::EOpCooperativeVectorOuterProductAccumulateNV,
     {T::VECTOR, T::VECTOR, T::SCALAR_ARRAY, T::UINT, T::UINT, T::INT, T::INT},
     false},
    {   "coopVecReduceSumAccumulateNV",
     O::EOpCooperativeVectorReduceSumAccumulateNV,
     {T::VECTOR, T::SCALAR_ARRAY, T::UINT},
     false},
};

constexpr std::size_t kMaximumOperands = [] {
    std::size_t max_count = 0;
    for (const auto& builtin : kMemoryBuiltins) {
        if (builtin.operands_.size() > max_count) {
            max_count = builtin.operands_.size();
        }
    }
    return max_count;
}();

/**
 * @brief Checks the element shape of a buffer or an ordinary scalar operand.
 * @param type Type of an operand, including its array shape.
 * @param minimum Smallest supported lane count.
 * @param maximum Largest supported lane count.
 * @return Whether the operand contains only ordinary components of the given width.
 */
bool OrdinaryShape(const IrType& type, unsigned minimum, unsigned maximum) noexcept {
    return type.vector_size_ >= minimum && type.vector_size_ <= maximum && type.matrix_cols_ == 0 &&
           !type.vector1_ && !type.coopvec_nv_ && !type.coopmat_nv_ && !type.coopmat_khr_ &&
           type.tensor_rank_arm_ == 0;
}

/**
 * @brief Recognizes ordinary integer or floating-point components of supported storage arrays.
 * @param basic Scalar component type.
 * @return Whether an array can carry this component in a cooperative vector operation.
 */
bool BufferComponent(B basic) noexcept {
    return basic == B::EbtFloat16 || basic == B::EbtFloat || basic == B::EbtDouble ||
           (basic >= B::EbtInt8 && basic <= B::EbtUint64);
}

}

/**
 * @brief Selects a cooperative vector overload and inserts only required input promotions.
 * @param call Parsed operation that owns its argument nodes.
 * @param first The first cooperative vector argument.
 * @param extensions Implicit numeric conversion policy at the call site.
 * @return Whether the call was resolved to a cooperative vector operation.
 */
bool ParserState::ResolveCooperativeVectorBuiltin(
    IrAggregate&     call,
    const IrNode&    first,
    ParserExtensions extensions) {
    const auto& vector = static_cast<const IrTyped&>(*first.GetTarget()).type_;
    if (essl_ || language_version_ < 450 || vector.array_sizes_ != nullptr) {
        return false;
    }

    if (std::string_view(call.name_).substr(0, 7) == "coopVec") {
        for (const auto& builtin : kMemoryBuiltins) {
            if (call.name_ != builtin.name_) {
                continue;
            }
            const auto*                     operand = &first;
            std::array<B, kMaximumOperands> components;
            unsigned                        count     = 0;
            bool                            converted = false;
            for (const auto expected : builtin.operands_) {
                if (operand == nullptr) {
                    return false;
                }
                const auto& type  = static_cast<const IrTyped&>(*operand->GetTarget()).type_;
                const auto  basic = type.basic_type_;
                auto        want  = basic;
                switch (expected) {
                case T::VECTOR:
                    if (!type.coopvec_nv_ || type.array_sizes_ != nullptr) {
                        return false;
                    }
                    break;
                case T::SCALAR_ARRAY:
                case T::VECTOR_ARRAY:
                    if (type.array_sizes_ == nullptr || type.array_sizes_->sizes_.size() != 1 ||
                        !BufferComponent(basic) ||
                        !OrdinaryShape(type, 1, expected == T::SCALAR_ARRAY ? 1 : 4)) {
                        return false;
                    }
                    break;
                case T::INT:
                case T::UINT:
                case T::BOOL:
                    want = expected == T::INT    ? B::EbtInt
                           : expected == T::UINT ? B::EbtUint
                                                 : B::EbtBool;
                    if (type.array_sizes_ != nullptr || !OrdinaryShape(type, 1, 1) ||
                        (basic != want && !CanPromoteNumeric(basic, want, extensions))) {
                        return false;
                    }
                    break;
                }
                converted |= basic != want;
                components[count++] = want;
                operand             = operand->GetSibling();
            }
            if (operand != nullptr) {
                return false;
            }
            if (converted) {
                ConvertCallArguments(call, components.data(), count, extensions);
            }
            call.op_               = builtin.op_;
            call.type_.basic_type_ = B::EbtVoid;
            if (builtin.writes_vector_) {
                call.builtin_output_argument_ = 0;
            }
            return true;
        }
        return false;
    }

    // Generic math prototypes inherit their parameterized result from the first operand.
    constexpr std::tuple<std::string_view, O, unsigned> math[] = {
        { "atan",  O::EOpAtan, 1},
        {"clamp", O::EOpClamp, 3},
        {  "exp",   O::EOpExp, 1},
        {  "fma",   O::EOpFma, 3},
        {  "log",   O::EOpLog, 1},
        {  "max",   O::EOpMax, 2},
        {  "min",   O::EOpMin, 2},
        { "step",  O::EOpStep, 2},
        { "tanh",  O::EOpTanh, 1},
    };
    for (const auto& [name, op, count] : math) {
        if (call.name_ != name) {
            continue;
        }
        const auto* operand = first.GetSibling();
        for (unsigned index = 1; index < count; ++index) {
            if (operand == nullptr) {
                return false;
            }
            const auto& type = static_cast<const IrTyped&>(*operand->GetTarget()).type_;
            if (!type.coopvec_nv_ || type.array_sizes_ != nullptr) {
                return false;
            }
            operand = operand->GetSibling();
        }
        if (operand != nullptr) {
            return false;
        }
        call.op_              = op;
        call.type_            = vector;
        call.type_.qualifier_ = {};
        return true;
    }
    return false;
}

}
