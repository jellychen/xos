/**
 * @file sp-cooperative-builtins.cc
 * @brief Resolves cooperative matrix memory operations and multiply-add overloads.
 */

#include "sp-state.h"
#include <algorithm>
#include <array>
#include <iterator>
#include <utility>

namespace GLSL {

namespace {

/**
 * @brief Tests the ordinary scalar form used by cooperative matrix index and layout operands.
 * @param type Argument type.
 * @return Whether the argument is scalar and can be checked against a numeric overload.
 */
bool Scalar(const IrType& type) noexcept {
    return type.array_sizes_ == nullptr && type.matrix_cols_ == 0 && type.vector_size_ == 1 &&
           !type.vector1_ && !type.coopmat_khr_ && !type.coopmat_nv_ && !type.coopvec_nv_ &&
           type.tensor_rank_arm_ == 0;
}

}

/**
 * @brief Selects the KHR or NV cooperative matrix operation and verifies its operands.
 * @param call Source call that receives the resolved operator and return type.
 * @param first Initial cooperative matrix argument.
 * @param extensions Numeric extensions active at the call site.
 * @return Whether a compatible cooperative matrix overload was found.
 */
bool ParserState::ResolveCooperativeBuiltin(
    IrAggregate&     call,
    const IrNode&    first,
    ParserExtensions extensions) {
    using B            = IrBasicType;
    using O            = IrOperatorKind;
    const auto& matrix = static_cast<const IrTyped&>(first).type_;
    if (matrix.array_sizes_ != nullptr) {
        return false;
    }

    const bool nv           = matrix.coopmat_nv_;
    const bool load         = call.name_ == (nv ? "coopMatLoadNV" : "coopMatLoad");
    const bool store        = call.name_ == (nv ? "coopMatStoreNV" : "coopMatStore");
    const bool multiply_add = call.name_ == (nv ? "coopMatMulAddNV" : "coopMatMulAdd");
    if (!load && !store && !multiply_add) {
        return false;
    }

    std::array<const IrType*, 5> args  = {};
    unsigned                     count = 0;
    for (const auto* arg = &first; arg != nullptr; arg = arg->GetSibling()) {
        if (count == args.size()) {
            return false;
        }
        args[count++] = &static_cast<const IrTyped&>(*arg->GetTarget()).type_;
    }

    if (multiply_add) {
        if ((count != 3 && (nv || count != 4)) || args[1]->array_sizes_ != nullptr ||
            args[2]->array_sizes_ != nullptr ||
            (nv && (!args[1]->coopmat_nv_ || !args[2]->coopmat_nv_)) ||
            (!nv && (!args[1]->coopmat_khr_ || !args[2]->coopmat_khr_)) ||
            (count == 4 && (!Scalar(*args[3]) || args[3]->basic_type_ != B::EbtInt))) {
            return false;
        }
        call.op_ = nv ? O::EOpCooperativeMatrixMulAddNV : O::EOpCooperativeMatrixMulAdd;
        // The accumulator supplies the full parameterized return type.
        call.type_            = *args[2];
        call.type_.qualifier_ = {};
        return true;
    }

    if (count != 5) {
        return false;
    }
    const auto& buffer = *args[1];
    if (buffer.array_sizes_ == nullptr || buffer.array_sizes_->sizes_.size() != 1 ||
        buffer.basic_type_ < B::EbtFloat || buffer.basic_type_ > B::EbtUint64 ||
        buffer.matrix_cols_ != 0 || buffer.coopmat_khr_ || buffer.coopmat_nv_ ||
        (buffer.vector_size_ != 1 && buffer.vector_size_ != 2 && buffer.vector_size_ != 4)) {
        return false;
    }

    // The buffer and matrix remain lvalues. Materialize only the ordinary
    // numeric input conversions selected by the GLSL overload.
    const B types[] = {
        matrix.basic_type_,
        buffer.basic_type_,
        B::EbtUint,
        B::EbtUint,
        nv ? B::EbtBool : B::EbtInt,
    };
    bool converted = false;
    for (unsigned i = 2; i < count; ++i) {
        if (!Scalar(*args[i])) {
            return false;
        }
        if (args[i]->basic_type_ != types[i]) {
            if (!CanPromoteNumeric(args[i]->basic_type_, types[i], extensions)) {
                return false;
            }
            converted = true;
        }
    }
    if (converted) {
        ConvertCallArguments(call, types, count, extensions);
    }
    call.op_ = nv ? (load ? O::EOpCooperativeMatrixLoadNV : O::EOpCooperativeMatrixStoreNV)
                  : (load ? O::EOpCooperativeMatrixLoad : O::EOpCooperativeMatrixStore);
    call.type_.basic_type_ = B::EbtVoid;
    return true;
}

/**
 * @brief Materializes the layout, matrix-use or operand-mask constant named by a shader.
 * @param token Source identifier carrying the location of the constant.
 * @param spelling Identifier to look up in the cooperative matrix constant set.
 * @return Arena-owned integer literal, or null when the name is unavailable.
 */
IrConstantUnion* ParserState::ResolveCooperativeConstant(
    const ParserToken& token,
    std::string_view   spelling) {
    if (essl_ || language_version_ < 450) {
        return nullptr;
    }
    constexpr std::string_view component_prefix = "gl_ComponentType";
    constexpr std::string_view layout_prefix    = "gl_CooperativeVectorMatrixLayout";
    if (spelling.substr(0, component_prefix.size()) == component_prefix) {
        constexpr std::pair<std::string_view, unsigned> components[] = {
            {             "Float16NV",          0},
            {             "Float32NV",          1},
            {             "Float64NV",          2},
            {          "SignedInt8NV",          3},
            {         "SignedInt16NV",          4},
            {         "SignedInt32NV",          5},
            {         "SignedInt64NV",          6},
            {        "UnsignedInt8NV",          7},
            {       "UnsignedInt16NV",          8},
            {       "UnsignedInt32NV",          9},
            {       "UnsignedInt64NV",         10},
            {    "SignedInt8PackedNV", 1000491000},
            {  "UnsignedInt8PackedNV", 1000491001},
            {           "FloatE4M3NV", 1000491002},
            {           "FloatE5M2NV", 1000491003},
        };
        const auto component = spelling.substr(component_prefix.size());
        for (const auto& [name, value] : components) {
            if (component == name) {
                return IndexConstant(token, value);
            }
        }
        return nullptr;
    }
    if (spelling.substr(0, layout_prefix.size()) == layout_prefix) {
        constexpr std::string_view layouts[] = {
            "RowMajorNV", "ColumnMajorNV", "InferencingOptimalNV", "TrainingOptimalNV"
        };
        const auto* match = std::find(
            std::begin(layouts), std::end(layouts), spelling.substr(layout_prefix.size()));
        return match != std::end(layouts) ? IndexConstant(token, match - std::begin(layouts))
                                          : nullptr;
    }
    constexpr std::pair<std::string_view, unsigned> values[] = {
        {                "gl_CooperativeMatrixLayoutColumnMajor",    1},
        {   "gl_CooperativeMatrixLayoutRowBlockedInterleavedARM", 4202},
        {"gl_CooperativeMatrixLayoutColumnBlockedInterleavedARM", 4203},
        {                   "gl_CooperativeMatrixLayoutRowMajor",    0},
        {              "gl_MatrixOperandsSaturatingAccumulation", 0x10},
        {                                        "gl_MatrixUseA",    0},
        {                              "gl_MatrixUseAccumulator",    2},
        {                                        "gl_MatrixUseB",    1},
    };
    for (const auto& [name, value] : values) {
        if (spelling == name) {
            return IndexConstant(token, value);
        }
    }
    return nullptr;
}

}
