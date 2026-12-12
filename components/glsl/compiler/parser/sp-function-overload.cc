/**
 * @file sp-function-overload.cc
 * @brief Selects user overloads under GLSL and ESSL implicit conversion rules.
 */

#include "sp-state.h"
#include "sp-value-type.h"

namespace GLSL {

namespace {

using B = IrBasicType;
using Q = IrStorageQualifier;

/**
 * @brief Reads the first formal parameter of a function with caller-supplied arguments.
 * @param function Callable prototype or definition.
 * @return First parameter, or null when the argument list is empty.
 */
const IrNode* Parameters(const IrAggregate& function) noexcept {
    const auto* first = function.GetChild()->GetSibling()->GetChild();
    return first != nullptr && first->As<IrAggregate>()->type_.basic_type_ == B::EbtVoid ? nullptr
                                                                                         : first;
}

/**
 * @brief Compares overload identity, treating a prototype and definition as one candidate.
 * @param first Candidate in the current binding chain.
 * @param second Other viable candidate of the same arity.
 * @return Whether both declarations have the same formal types.
 */
bool SameSignature(const IrAggregate& first, const IrAggregate& second) noexcept {
    const auto* other = Parameters(second);
    for (const auto* param = Parameters(first); param != nullptr; param = param->GetSibling()) {
        if (!SpSameValueType(param->As<IrAggregate>()->type_, other->As<IrAggregate>()->type_)) {
            return false;
        }
        other = other->GetSibling();
    }
    return true;
}

/**
 * @brief Compares two already viable conversions for one actual argument.
 * @param argument Source argument component type.
 * @param candidate Component type of the candidate parameter.
 * @param incumbent Component type of the current matching parameter.
 * @param explicit_types Whether the explicit arithmetic promotion ranks apply.
 * @param nv_types Whether desktop NV implicit conversion preferences apply.
 * @return True if the candidate's conversion is strictly better at this argument.
 */
bool BetterConversion(
    B    argument,
    B    candidate,
    B    incumbent,
    bool explicit_types,
    bool nv_types) noexcept {
    if (candidate == incumbent || incumbent == argument) {
        return false;
    }
    if (candidate == argument) {
        return true;
    }
    if (explicit_types) {
        const auto promotes = [argument](B destination) {
            const bool integer = argument >= B::EbtInt8 && argument <= B::EbtUint16;
            const bool floating =
                argument >= B::EbtFloat && argument <= B::EbtFloatE4M3 && argument != B::EbtDouble;
            return (integer && destination == B::EbtInt) ||
                   (floating && destination == B::EbtDouble);
        };
        return promotes(candidate) && !promotes(incumbent);
    }

    if (nv_types && argument >= B::EbtInt8 && argument <= B::EbtUint) {
        const bool unsigned_source =
            argument == B::EbtUint8 || argument == B::EbtUint16 || argument == B::EbtUint;
        const auto standard = unsigned_source ? B::EbtUint : B::EbtInt;
        if (argument != standard && (candidate == standard || incumbent == standard)) {
            return candidate == standard;
        }
        const auto wide = unsigned_source ? B::EbtUint64 : B::EbtInt64;
        if (candidate == wide || incumbent == wide) {
            return candidate == wide;
        }
    }
    if (argument == B::EbtFloat && candidate == B::EbtDouble) {
        return true;
    }
    return candidate == B::EbtFloat && incumbent == B::EbtDouble;
}

}

/**
 * @brief Selects a unique viable overload using the active profile's conversion ranking.
 * @param call Original arguments and the called spelling.
 * @param visible Most recent binding of the called spelling.
 * @param extensions Extensions that modify implicit conversion or candidate preference.
 * @return Matching declaration, or null for an unavailable or ambiguous conversion.
 */
const IrAggregate* ParserState::FindConvertingOverload(
    const IrAggregate&   call,
    const ParserBinding& visible,
    ParserExtensions     extensions) const noexcept {
    const bool explicit_types =
        (extensions & EXPLICIT_TYPES) != 0 && language_version_ >= (essl_ ? 310 : 400);
    if (language_version_ < (essl_ ? 310 : 120) ||
        (essl_ && !explicit_types && (extensions & ESSL_IMPLICIT_CONVERSIONS) == 0)) {
        return nullptr;
    }
    const bool ranked =
        explicit_types ||
        (!essl_ && (language_version_ >= 400 ||
                    (extensions & (ARB_GPU_SHADER5 | ARB_GPU_SHADER_FP64 | NV_GPU_SHADER5)) != 0));
    const bool  nv_types  = (extensions & NV_GPU_SHADER5) != 0;
    const auto* arguments = call.GetChild()->GetSibling();

    const auto viable = [&](const ParserBinding& binding) -> const IrAggregate* {
        if (binding.name_ != call.name_ || binding.scope_level_ != visible.scope_level_) {
            return nullptr;
        }
        const auto* function = binding.declaration_->As<IrAggregate>();
        if (function == nullptr || function->op_ != IrOperatorKind::EOpFunction) {
            return nullptr;
        }
        const auto* actual = arguments;
        for (const auto* param = Parameters(*function); param != nullptr;
             param             = param->GetSibling()) {
            if (actual == nullptr) {
                return nullptr;
            }
            const auto& from = static_cast<const IrTyped&>(*actual->GetTarget()).type_;
            const auto& to   = param->As<IrAggregate>()->type_;
            if (!SpSameValueType(from, to)) {
                const auto storage   = to.qualifier_.storage_;
                auto       promoted  = from;
                promoted.basic_type_ = to.basic_type_;
                if (from.basic_type_ == to.basic_type_ || from.array_sizes_ != nullptr ||
                    from.coopmat_khr_ || from.coopmat_nv_ || from.coopvec_nv_ ||
                    from.tensor_rank_arm_ != 0 || to.qualifier_.spirv_by_reference_ ||
                    !SpSameValueType(promoted, to) ||
                    (storage != Q::EvqOut &&
                     !CanPromoteNumeric(from.basic_type_, to.basic_type_, extensions)) ||
                    ((storage == Q::EvqOut || storage == Q::EvqInOut) &&
                     !CanPromoteNumeric(to.basic_type_, from.basic_type_, extensions))) {
                    return nullptr;
                }
            }
            actual = actual->GetSibling();
        }
        return actual == nullptr ? function : nullptr;
    };

    const auto better = [&](const IrAggregate& candidate, const IrAggregate& incumbent) {
        const auto* left      = Parameters(candidate);
        const auto* right     = Parameters(incumbent);
        bool        advantage = false;
        for (const auto* arg = arguments; arg != nullptr; arg = arg->GetSibling()) {
            const auto src = static_cast<const IrTyped&>(*arg->GetTarget()).type_.basic_type_;
            const auto dst = left->As<IrAggregate>()->type_.basic_type_;
            const auto alternative = right->As<IrAggregate>()->type_.basic_type_;
            if (BetterConversion(src, alternative, dst, explicit_types, nv_types)) {
                return false;
            }
            advantage |= BetterConversion(src, dst, alternative, explicit_types, nv_types);
            left  = left->GetSibling();
            right = right->GetSibling();
        }
        return advantage;
    };

    const IrAggregate* best      = nullptr;
    bool               competing = false;
    for (auto* entry = &visible; entry != nullptr; entry = entry->bucket_previous_) {
        const auto* candidate = viable(*entry);
        if (candidate == nullptr) {
            continue;
        }
        if (best == nullptr) {
            best = candidate;
        } else if (!SameSignature(*candidate, *best)) {
            if (!ranked) {
                return nullptr;
            }
            competing = true;
            if (better(*candidate, *best)) {
                best = candidate;
            }
        }
    }
    // Recheck the final choice against the other viable signatures. Walking the
    // existing bindings keeps the overload path free of a candidate buffer.
    if (competing) {
        for (auto* entry = &visible; entry != nullptr; entry = entry->bucket_previous_) {
            const auto* candidate = viable(*entry);
            if (candidate != nullptr && !SameSignature(*best, *candidate) &&
                !better(*best, *candidate)) {
                return nullptr;
            }
        }
    }
    return best;
}

}
