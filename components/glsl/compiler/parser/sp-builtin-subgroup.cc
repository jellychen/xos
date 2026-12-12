/**
 * @file sp-builtin-subgroup.cc
 * @brief Resolves scalar and vector subgroup operations.
 */

#include "sp-state.h"
#include <algorithm>
#include <iterator>

namespace GLSL {

namespace {

using B = IrBasicType;
using O = IrOperatorKind;

/**
 * @brief Restricts a subgroup operand or describes the result of the operation.
 */
enum class SubgroupType {
    NONE,
    BOOL,
    INT,
    UINT,
    MASK,
    VALUE,
    ARITHMETIC,
    LOGICAL,
};

/**
 * @brief Additional index, size or ballot arguments following a subgroup value.
 */
enum class SubgroupSuffix {
    NONE,
    INDEX,
    INDEX_AND_SIZE,
    MASK,
};

using T = SubgroupType;
using A = SubgroupSuffix;

/**
 * @brief Exact subgroup spelling and its operand and result shape requirements.
 */
struct SubgroupBuiltin {
    /**
     * @brief Source identifier.
     */
    std::string_view name_;

    /**
     * @brief Semantic operator.
     */
    O op_;

    /**
     * @brief First operand's type family.
     */
    T first_;

    /**
     * @brief Additional operands following the first.
     */
    A suffix_;

    /**
     * @brief Type returned to the enclosing expression.
     */
    T result_;
};

/**
 * @brief Sorted subgroup overload families, including partitioned arithmetic.
 */
constexpr SubgroupBuiltin kSubgroups[] = {
    {                      "subgroupAdd",O::EOpSubgroupAdd,T::ARITHMETIC,A::NONE,T::VALUE                                                                                                    },
    {                      "subgroupAll",                O::EOpSubgroupAll,       T::BOOL,  A::NONE,  T::BOOL},
    {                 "subgroupAllEqual",           O::EOpSubgroupAllEqual,      T::VALUE,  A::NONE,  T::BOOL},
    {                      "subgroupAnd",                O::EOpSubgroupAnd,    T::LOGICAL,  A::NONE, T::VALUE},
    {                      "subgroupAny",                O::EOpSubgroupAny,       T::BOOL,  A::NONE,  T::BOOL},
    {                   "subgroupBallot",             O::EOpSubgroupBallot,       T::BOOL,  A::NONE,  T::MASK},
    {           "subgroupBallotBitCount",     O::EOpSubgroupBallotBitCount,       T::MASK,  A::NONE,  T::UINT},
    {         "subgroupBallotBitExtract",   O::EOpSubgroupBallotBitExtract,       T::MASK, A::INDEX,  T::BOOL},
    {  "subgroupBallotExclusiveBitCount",
     O::EOpSubgroupBallotExclusiveBitCount,
     T::MASK,
     A::NONE,
     T::UINT                                                                                                 },
    {            "subgroupBallotFindLSB",      O::EOpSubgroupBallotFindLSB,       T::MASK,  A::NONE,  T::UINT},
    {            "subgroupBallotFindMSB",      O::EOpSubgroupBallotFindMSB,       T::MASK,  A::NONE,  T::UINT},
    {  "subgroupBallotInclusiveBitCount",
     O::EOpSubgroupBallotInclusiveBitCount,
     T::MASK,
     A::NONE,
     T::UINT                                                                                                 },
    {                "subgroupBroadcast",          O::EOpSubgroupBroadcast,      T::VALUE, A::INDEX, T::VALUE},
    {           "subgroupBroadcastFirst",     O::EOpSubgroupBroadcastFirst,      T::VALUE,  A::NONE, T::VALUE},
    {             "subgroupClusteredAdd",       O::EOpSubgroupClusteredAdd, T::ARITHMETIC, A::INDEX, T::VALUE},
    {             "subgroupClusteredAnd",       O::EOpSubgroupClusteredAnd,    T::LOGICAL, A::INDEX, T::VALUE},
    {             "subgroupClusteredMax",       O::EOpSubgroupClusteredMax, T::ARITHMETIC, A::INDEX, T::VALUE},
    {             "subgroupClusteredMin",       O::EOpSubgroupClusteredMin, T::ARITHMETIC, A::INDEX, T::VALUE},
    {             "subgroupClusteredMul",       O::EOpSubgroupClusteredMul, T::ARITHMETIC, A::INDEX, T::VALUE},
    {              "subgroupClusteredOr",        O::EOpSubgroupClusteredOr,    T::LOGICAL, A::INDEX, T::VALUE},
    {          "subgroupClusteredRotate",
     O::EOpSubgroupClusteredRotate,
     T::VALUE,
     A::INDEX_AND_SIZE,
     T::VALUE                                                                                                },
    {             "subgroupClusteredXor",       O::EOpSubgroupClusteredXor,    T::LOGICAL, A::INDEX, T::VALUE},
    {                    "subgroupElect",              O::EOpSubgroupElect,       T::NONE,  A::NONE,  T::BOOL},
    {             "subgroupExclusiveAdd",       O::EOpSubgroupExclusiveAdd, T::ARITHMETIC,  A::NONE, T::VALUE},
    {             "subgroupExclusiveAnd",       O::EOpSubgroupExclusiveAnd,    T::LOGICAL,  A::NONE, T::VALUE},
    {             "subgroupExclusiveMax",       O::EOpSubgroupExclusiveMax, T::ARITHMETIC,  A::NONE, T::VALUE},
    {             "subgroupExclusiveMin",       O::EOpSubgroupExclusiveMin, T::ARITHMETIC,  A::NONE, T::VALUE},
    {             "subgroupExclusiveMul",       O::EOpSubgroupExclusiveMul, T::ARITHMETIC,  A::NONE, T::VALUE},
    {              "subgroupExclusiveOr",        O::EOpSubgroupExclusiveOr,    T::LOGICAL,  A::NONE, T::VALUE},
    {             "subgroupExclusiveXor",       O::EOpSubgroupExclusiveXor,    T::LOGICAL,  A::NONE, T::VALUE},
    {             "subgroupInclusiveAdd",       O::EOpSubgroupInclusiveAdd, T::ARITHMETIC,  A::NONE, T::VALUE},
    {             "subgroupInclusiveAnd",       O::EOpSubgroupInclusiveAnd,    T::LOGICAL,  A::NONE, T::VALUE},
    {             "subgroupInclusiveMax",       O::EOpSubgroupInclusiveMax, T::ARITHMETIC,  A::NONE, T::VALUE},
    {             "subgroupInclusiveMin",       O::EOpSubgroupInclusiveMin, T::ARITHMETIC,  A::NONE, T::VALUE},
    {             "subgroupInclusiveMul",       O::EOpSubgroupInclusiveMul, T::ARITHMETIC,  A::NONE, T::VALUE},
    {              "subgroupInclusiveOr",        O::EOpSubgroupInclusiveOr,    T::LOGICAL,  A::NONE, T::VALUE},
    {             "subgroupInclusiveXor",       O::EOpSubgroupInclusiveXor,    T::LOGICAL,  A::NONE, T::VALUE},
    {            "subgroupInverseBallot",      O::EOpSubgroupInverseBallot,       T::MASK,  A::NONE,  T::BOOL},
    {                      "subgroupMax",                O::EOpSubgroupMax, T::ARITHMETIC,  A::NONE, T::VALUE},
    {                      "subgroupMin",                O::EOpSubgroupMin, T::ARITHMETIC,  A::NONE, T::VALUE},
    {                      "subgroupMul",                O::EOpSubgroupMul, T::ARITHMETIC,  A::NONE, T::VALUE},
    {                       "subgroupOr",                 O::EOpSubgroupOr,    T::LOGICAL,  A::NONE, T::VALUE},
    {              "subgroupPartitionNV",          O::EOpSubgroupPartition,      T::VALUE,  A::NONE,  T::MASK},
    {         "subgroupPartitionedAddNV",     O::EOpSubgroupPartitionedAdd, T::ARITHMETIC,  A::MASK, T::VALUE},
    {         "subgroupPartitionedAndNV",     O::EOpSubgroupPartitionedAnd,    T::LOGICAL,  A::MASK, T::VALUE},
    {"subgroupPartitionedExclusiveAddNV",
     O::EOpSubgroupPartitionedExclusiveAdd,
     T::ARITHMETIC,
     A::MASK,
     T::VALUE                                                                                                },
    {"subgroupPartitionedExclusiveAndNV",
     O::EOpSubgroupPartitionedExclusiveAnd,
     T::LOGICAL,
     A::MASK,
     T::VALUE                                                                                                },
    {"subgroupPartitionedExclusiveMaxNV",
     O::EOpSubgroupPartitionedExclusiveMax,
     T::ARITHMETIC,
     A::MASK,
     T::VALUE                                                                                                },
    {"subgroupPartitionedExclusiveMinNV",
     O::EOpSubgroupPartitionedExclusiveMin,
     T::ARITHMETIC,
     A::MASK,
     T::VALUE                                                                                                },
    {"subgroupPartitionedExclusiveMulNV",
     O::EOpSubgroupPartitionedExclusiveMul,
     T::ARITHMETIC,
     A::MASK,
     T::VALUE                                                                                                },
    { "subgroupPartitionedExclusiveOrNV",
     O::EOpSubgroupPartitionedExclusiveOr,
     T::LOGICAL,
     A::MASK,
     T::VALUE                                                                                                },
    {"subgroupPartitionedExclusiveXorNV",
     O::EOpSubgroupPartitionedExclusiveXor,
     T::LOGICAL,
     A::MASK,
     T::VALUE                                                                                                },
    {"subgroupPartitionedInclusiveAddNV",
     O::EOpSubgroupPartitionedInclusiveAdd,
     T::ARITHMETIC,
     A::MASK,
     T::VALUE                                                                                                },
    {"subgroupPartitionedInclusiveAndNV",
     O::EOpSubgroupPartitionedInclusiveAnd,
     T::LOGICAL,
     A::MASK,
     T::VALUE                                                                                                },
    {"subgroupPartitionedInclusiveMaxNV",
     O::EOpSubgroupPartitionedInclusiveMax,
     T::ARITHMETIC,
     A::MASK,
     T::VALUE                                                                                                },
    {"subgroupPartitionedInclusiveMinNV",
     O::EOpSubgroupPartitionedInclusiveMin,
     T::ARITHMETIC,
     A::MASK,
     T::VALUE                                                                                                },
    {"subgroupPartitionedInclusiveMulNV",
     O::EOpSubgroupPartitionedInclusiveMul,
     T::ARITHMETIC,
     A::MASK,
     T::VALUE                                                                                                },
    { "subgroupPartitionedInclusiveOrNV",
     O::EOpSubgroupPartitionedInclusiveOr,
     T::LOGICAL,
     A::MASK,
     T::VALUE                                                                                                },
    {"subgroupPartitionedInclusiveXorNV",
     O::EOpSubgroupPartitionedInclusiveXor,
     T::LOGICAL,
     A::MASK,
     T::VALUE                                                                                                },
    {         "subgroupPartitionedMaxNV",     O::EOpSubgroupPartitionedMax, T::ARITHMETIC,  A::MASK, T::VALUE},
    {         "subgroupPartitionedMinNV",     O::EOpSubgroupPartitionedMin, T::ARITHMETIC,  A::MASK, T::VALUE},
    {         "subgroupPartitionedMulNV",     O::EOpSubgroupPartitionedMul, T::ARITHMETIC,  A::MASK, T::VALUE},
    {          "subgroupPartitionedOrNV",      O::EOpSubgroupPartitionedOr,    T::LOGICAL,  A::MASK, T::VALUE},
    {         "subgroupPartitionedXorNV",     O::EOpSubgroupPartitionedXor,    T::LOGICAL,  A::MASK, T::VALUE},
    {                  "subgroupQuadAll",            O::EOpSubgroupQuadAll,       T::BOOL,  A::NONE,  T::BOOL},
    {                  "subgroupQuadAny",            O::EOpSubgroupQuadAny,       T::BOOL,  A::NONE,  T::BOOL},
    {            "subgroupQuadBroadcast",      O::EOpSubgroupQuadBroadcast,      T::VALUE, A::INDEX, T::VALUE},
    {         "subgroupQuadSwapDiagonal",   O::EOpSubgroupQuadSwapDiagonal,      T::VALUE,  A::NONE, T::VALUE},
    {       "subgroupQuadSwapHorizontal", O::EOpSubgroupQuadSwapHorizontal,      T::VALUE,  A::NONE, T::VALUE},
    {         "subgroupQuadSwapVertical",   O::EOpSubgroupQuadSwapVertical,      T::VALUE,  A::NONE, T::VALUE},
    {                   "subgroupRotate",             O::EOpSubgroupRotate,      T::VALUE, A::INDEX, T::VALUE},
    {                  "subgroupShuffle",            O::EOpSubgroupShuffle,      T::VALUE, A::INDEX, T::VALUE},
    {              "subgroupShuffleDown",        O::EOpSubgroupShuffleDown,      T::VALUE, A::INDEX, T::VALUE},
    {                "subgroupShuffleUp",          O::EOpSubgroupShuffleUp,      T::VALUE, A::INDEX, T::VALUE},
    {               "subgroupShuffleXor",         O::EOpSubgroupShuffleXor,      T::VALUE, A::INDEX, T::VALUE},
    {                      "subgroupXor",                O::EOpSubgroupXor,    T::LOGICAL,  A::NONE, T::VALUE},
};

static_assert([] {
    for (std::size_t i = 1; i < std::size(kSubgroups); ++i) {
        if (kSubgroups[i - 1].name_ >= kSubgroups[i].name_) {
            return false;
        }
    }
    return true;
}());

/**
 * @brief Checks one scalar or vector operand and advances the argument list.
 * @param argument Next argument.
 * @param expected Required type family.
 * @param use_double Whether these subgroup overloads expose double components.
 * @return Whether the operand matched.
 */
bool Consume(const IrNode*& argument, T expected, bool use_double) noexcept {
    if (argument == nullptr) {
        return false;
    }
    const auto& type = static_cast<const IrTyped&>(*argument).type_;
    if (type.array_sizes_ != nullptr || type.matrix_cols_ != 0 || type.vector1_ ||
        type.vector_size_ < 1 || type.vector_size_ > 4 || type.coopvec_nv_ || type.coopmat_nv_ ||
        type.coopmat_khr_) {
        return false;
    }

    const auto basic = type.basic_type_;
    const bool floating =
        basic == B::EbtFloat || basic == B::EbtFloat16 || (use_double && basic == B::EbtDouble);
    const bool integer = basic >= B::EbtInt8 && basic <= B::EbtUint64;
    const bool boolean = basic == B::EbtBool;
    bool       matches;
    switch (expected) {
    case T::BOOL:       matches = boolean && type.vector_size_ == 1; break;
    case T::INT:        matches = basic == B::EbtInt && type.vector_size_ == 1; break;
    case T::UINT:       matches = basic == B::EbtUint && type.vector_size_ == 1; break;
    case T::MASK:       matches = basic == B::EbtUint && type.vector_size_ == 4; break;
    case T::VALUE:      matches = floating || integer || boolean; break;
    case T::ARITHMETIC: matches = floating || integer; break;
    case T::LOGICAL:    matches = integer || boolean; break;
    case T::NONE:       matches = false; break;
    }
    if (matches) {
        argument = argument->GetSibling();
    }
    return matches;
}

}

/**
 * @brief Types subgroup operations with exact data, lane and ballot argument types.
 * @param call Unbound source call.
 * @param argument First source argument, or null for a zero-argument vote.
 * @param extensions Numeric extensions active at the call site.
 * @return Whether a subgroup operation was resolved.
 */
bool ParserState::ResolveSubgroupBuiltin(
    IrAggregate&     call,
    const IrNode*    argument,
    ParserExtensions extensions) {
    const auto name = std::string_view(call.name_);
    if (!essl_ && language_version_ >= 450 &&
        (extensions & (ARB_SHADER_BALLOT | AMD_SHADER_BALLOT)) != 0 && argument != nullptr &&
        ResolveLegacyBallotBuiltin(call, *argument, extensions)) {
        return true;
    }
    if (!essl_ && argument != nullptr && argument->GetSibling() == nullptr &&
        name.substr(0, 8) != "subgroup") {
        IrOperatorKind operation = O::EOpNull;
        const bool     core_vote = language_version_ >= 460;
        const bool arb_vote = language_version_ >= 430 && (extensions & ARB_SHADER_GROUP_VOTE) != 0;
        const bool nv_vote  = language_version_ >= 150 && (extensions & NV_GPU_SHADER5) != 0;
        if ((core_vote && name == "anyInvocation") || (arb_vote && name == "anyInvocationARB") ||
            (nv_vote && name == "anyThreadNV")) {
            operation = O::EOpAnyInvocation;
        } else if (
            (core_vote && name == "allInvocations") || (arb_vote && name == "allInvocationsARB") ||
            (nv_vote && name == "allThreadsNV")) {
            operation = O::EOpAllInvocations;
        } else if (
            (core_vote && name == "allInvocationsEqual") ||
            (arb_vote && name == "allInvocationsEqualARB") ||
            (nv_vote && name == "allThreadsEqualNV")) {
            operation = O::EOpAllInvocationsEqual;
        }
        if (operation != O::EOpNull && Consume(argument, T::BOOL, false)) {
            call.op_               = operation;
            call.type_.basic_type_ = B::EbtBool;
            return true;
        }
        return false;
    }
    if (name.substr(0, 8) != "subgroup" || language_version_ < (essl_ ? 310 : 140)) {
        return false;
    }

    const auto* entry = std::lower_bound(
        std::begin(kSubgroups),
        std::end(kSubgroups),
        name,
        [](const SubgroupBuiltin& builtin, std::string_view spelling) {
            return builtin.name_ < spelling;
        });
    if (entry == std::end(kSubgroups) || entry->name_ != name) {
        return false;
    }

    const auto* first      = static_cast<const IrTyped*>(argument);
    const bool  use_double = !essl_ && language_version_ >= 400;
    if (entry->first_ != T::NONE && !Consume(argument, entry->first_, use_double)) {
        return false;
    }
    bool       converted_index = false;
    const auto consume_index   = [&] {
        if (Consume(argument, T::UINT, use_double)) {
            return true;
        }
        if (!CanPromoteNumeric(B::EbtInt, B::EbtUint, extensions) ||
            !Consume(argument, T::INT, use_double)) {
            return false;
        }
        converted_index = true;
        return true;
    };
    switch (entry->suffix_) {
    case A::NONE: break;
    case A::MASK:
        if (!Consume(argument, T::MASK, use_double)) {
            return false;
        }
        break;
    case A::INDEX_AND_SIZE:
        if (!consume_index()) {
            return false;
        }
        [[fallthrough]];
    case A::INDEX:
        if (!consume_index()) {
            return false;
        }
        break;
    }
    if (argument != nullptr) {
        return false;
    }

    call.op_ = entry->op_;
    switch (entry->result_) {
    case T::BOOL: call.type_.basic_type_ = B::EbtBool; break;
    case T::UINT: call.type_.basic_type_ = B::EbtUint; break;
    case T::MASK:
        call.type_.basic_type_  = B::EbtUint;
        call.type_.vector_size_ = 4;
        break;
    default:
        call.type_.basic_type_  = first->type_.basic_type_;
        call.type_.vector_size_ = first->type_.vector_size_;
        break;
    }
    if (converted_index) {
        const B parameters[] = {first->type_.basic_type_, B::EbtUint, B::EbtUint};
        ConvertCallArguments(
            call, parameters, entry->suffix_ == A::INDEX_AND_SIZE ? 3 : 2, extensions);
    }
    return true;
}

}
