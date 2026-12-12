/**
 * @file sp-aggregate-constructor.cc
 * @brief Folds exact array and structure constructors into contiguous arena storage.
 */

#include "sp-state.h"
#include "sp-value-type.h"
#include <memory>

namespace GLSL {

/**
 * @brief Validates each argument's full shape before allocating one flattened payload.
 * @param call Typed constructor or initializer list.
 * @param first First value in constructor order.
 * @return Constant aggregate if all values are known and require no conversion.
 */
IrTyped* ParserState::FoldAggregateConstructor(IrAggregate& call, const IrNode* first) {
    const auto& type  = call.type_;
    const auto  total = SpConstantComponents(type);
    if (total == 0) {
        return &call;
    }

    const bool array = type.array_sizes_ != nullptr && !type.array_sizes_->sizes_.empty();
    if (!array && type.structure_ == nullptr) {
        return &call;
    }
    const auto  element = array ? ArrayElementType(type) : IrType{};
    const auto  slots   = array ? type.array_sizes_->sizes_.front().size_ : type.structure_->size();
    const auto  width   = array ? SpConstantComponents(element) : 0;
    std::size_t slot    = 0;
    for (auto* argument = first; argument != nullptr; argument = argument->GetSibling(), ++slot) {
        if (slot >= slots) {
            return &call;
        }
        const auto* expected = array ? &element : (*type.structure_)[slot].type_;
        const auto* value    = argument->GetTarget()->As<IrConstantUnion>();
        if (expected == nullptr || value == nullptr || !SpSameValueType(value->type_, *expected) ||
            value->const_array_.Size() != (array ? width : SpConstantComponents(*expected))) {
            return &call;
        }
    }
    if (slot != slots) {
        return &call;
    }

    auto* values = arena_.ArrayStorage<IrConstant>(total);
    auto* cursor = values;
    for (auto* argument = first; argument != nullptr; argument = argument->GetSibling()) {
        const auto& payload = argument->GetTarget()->As<IrConstantUnion>()->const_array_;
        cursor              = std::uninitialized_copy_n(&payload[0], payload.Size(), cursor);
    }
    return Constant(type, IrConstantArray(values, total), call);
}

}
