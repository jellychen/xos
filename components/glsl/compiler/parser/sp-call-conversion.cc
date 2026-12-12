/**
 * @file sp-call-conversion.cc
 * @brief Adds implicit input conversions and copy-out assignments to resolved calls.
 */

#include "sp-state.h"
#include "sp-expression-precision.h"
#include "sp-value-type.h"

namespace GLSL {

/**
 * @brief Preserves argument order while adding input conversions and ordered write-backs.
 * @param call Call with the arguments still in source form.
 * @param function Selected overload whose parameters determine conversion direction.
 * @param extensions Numeric conversion rules at the call site.
 * @return Call expression, including any copy-out assignments and saved result.
 */
IrTyped* ParserState::LowerUserCall(
    IrAggregate&       call,
    const IrAggregate& function,
    ParserExtensions   extensions) {
    call.resolved_function_        = &function;
    call.user_defined_             = true;
    call.type_                     = function.type_;
    call.type_.qualifier_.storage_ = IrStorageQualifier::EvqTemporary;
    return LowerCallArguments(
        call, function.GetChild()->GetSibling()->GetChild(), nullptr, extensions);
}

/**
 * @brief Writes a sparse builtin's texel through the same temporary conversion as a user call.
 * @param call Sparse operation with its output position already validated.
 * @param extensions Numeric conversion rules at the call site.
 * @return Typed sparse call or call with saved residency result and converted texel.
 */
IrTyped* ParserState::LowerSparseCall(IrAggregate& call, ParserExtensions extensions) {
    const auto* resource = call.GetChild()->GetSibling();
    const auto  basic    = static_cast<const IrTyped&>(*resource).type_.sampler_.type_;
    const auto* output   = resource;
    for (unsigned index = 0; index < call.builtin_output_argument_; ++index) {
        output = output->GetSibling();
    }
    const auto& actual = static_cast<const IrTyped&>(*output).type_;
    if (actual.basic_type_ == basic) {
        return &call;
    }
    auto texel                = actual;
    texel.basic_type_         = basic;
    texel.qualifier_.storage_ = IrStorageQualifier::EvqOut;
    return LowerCallArguments(call, nullptr, &texel, extensions);
}

/**
 * @brief Lowers conversions while preserving which argument each write-back targets.
 * @param call Typed call with original argument nodes.
 * @param param First formal parameter of a selected user overload, when present.
 * @param builtin_output Typed destination of a built-in's output, when present.
 * @param extensions Numeric conversion rules at the call site.
 * @param copy_generic_output Whether a generic prototype needs a temporary of the concrete type.
 * @return Call followed by any necessary output conversions and its saved result.
 */
IrTyped* ParserState::LowerCallArguments(
    IrAggregate&     call,
    const IrNode*    param,
    const IrType*    builtin_output,
    ParserExtensions extensions,
    bool             copy_generic_output) {
    using B = IrBasicType;
    using O = IrOperatorKind;
    using P = IrPrecisionQualifier;
    using Q = IrStorageQualifier;
    using R = IrChildRole;

    const auto temporary = [&](const IrType& type, std::string_view name, long long identity) {
        auto* symbol                        = arena_.Make<IrSymbol>();
        symbol->name_                       = name;
        symbol->mangled_name_               = IrSymbol::kCopyTemporary;
        symbol->id_                         = identity;
        symbol->stage_                      = stage_;
        symbol->type_                       = type;
        const auto precision                = symbol->type_.qualifier_.precision_;
        symbol->type_.qualifier_            = {};
        symbol->type_.qualifier_.precision_ = precision;
        symbol->location_                   = call.location_;
        symbol->span_                       = call.span_;
        return symbol;
    };
    const auto combine = [&](O operation, IrTyped& left, IrTyped& right, const IrNode& source) {
        auto* node  = arena_.Make<IrBinary>(operation);
        node->type_ = operation == O::EOpComma ? call.type_ : left.type_;
        if (operation == O::EOpAssign) {
            node->type_.qualifier_.non_uniform_ = false;
            const auto precision                = left.type_.qualifier_.precision_;
            if (precision != P::EpqNone || right.type_.qualifier_.precision_ != P::EpqNone) {
                node->type_.qualifier_.precision_ = SpResolveBinaryPrecision(
                    left.type_.basic_type_, operation, precision, right, &left);
            }
        }
        node->location_ = source.location_;
        node->span_     = source.span_;
        Attach(*node, &left, R::LEFT);
        Attach(*node, &right, R::RIGHT);
        return node;
    };

    IrTyped*    sequence   = &call;
    IrSymbol*   result_use = nullptr;
    auto*       argument   = call.GetChild()->GetSibling();
    const auto* last       = argument;
    while (last->GetSibling() != nullptr) {
        last = last->GetSibling();
    }
    for (unsigned index = 0;; ++index) {
        auto* const next   = argument->GetSibling();
        auto*       value  = static_cast<IrTyped*>(argument->GetTarget());
        const auto* formal = param != nullptr ? &param->As<IrAggregate>()->type_
                             : index == call.builtin_output_argument_ ? builtin_output
                                                                      : nullptr;
        if (!call.RemoveChild(*argument)) {
            Fail("Converted argument did not belong to its call");
        }

        if (formal == nullptr || (!copy_generic_output && SpSameValueType(value->type_, *formal))) {
            Attach(call, argument);
        } else if (copy_generic_output || formal->qualifier_.storage_ == Q::EvqOut) {
            // Capture the result before the first write-back. Each temporary
            // has one symbol identity shared by the call and its later read.
            if (sequence == &call && call.type_.basic_type_ != B::EbtVoid) {
                const auto identity = next_symbol_++;
                auto*      store    = temporary(call.type_, "tempReturn", identity);
                result_use          = temporary(call.type_, "tempReturn", identity);
                sequence            = combine(O::EOpAssign, *store, call, call);
            }

            const auto identity = next_symbol_++;
            auto*      passed   = temporary(*formal, "tempArg", identity);
            auto*      copy     = temporary(*formal, "tempArg", identity);
            Attach(call, passed);
            auto* converted = ConvertNumeric(*copy, value->type_.basic_type_, extensions);
            auto* copy_out  = combine(O::EOpAssign, *value, *converted, *value);
            sequence        = combine(O::EOpComma, *sequence, *copy_out, call);
        } else {
            Attach(call, ConvertNumeric(*value, formal->basic_type_, extensions));
        }
        if (argument == last) {
            break;
        }
        argument = next;
        if (param != nullptr) {
            param = param->GetSibling();
        }
    }

    return result_use == nullptr ? sequence : combine(O::EOpComma, *sequence, *result_use, call);
}
}
