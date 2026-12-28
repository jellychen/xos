/**
 * @file array.cc
 * @brief Record checked private array accesses and aliases of bound device storage.
 */

#include "array.h"

#include "array-access.h"
#include "fabric-access.h"
#include "array-storage.h"
#include "integer-access.h"
#include "atomic.h"
#include "../ir/recording.h"

#include <array>
#include <stdexcept>

namespace XOS::Parallix {

namespace {

using Detail::ArrayStorage;

/**
 * @brief Flatten a checked tuple without wrapping out-of-range coordinates.
 * @param array Fixed array or pointer view.
 * @param coordinates Unsigned indices matching the recorded rank.
 * @return Row-major offset or the element count on failure.
 * @throws std::logic_error For invalid handles, rank or index types.
 */
Value Offset(Value array, std::initializer_list<Value> coordinates) {
    const auto storage = Detail::Recording::Current().Recall<ArrayStorage>(array);
    if (coordinates.size() != storage.shape_.size()) {
        throw std::invalid_argument("Array coordinate rank mismatch");
    }
    const auto zero = UInt(0), one = UInt(1);
    auto       invalid = zero, index = zero;
    unsigned   axis = 0;
    for (auto coordinate : coordinates) {
        const auto width = UInt(storage.shape_[axis++]);
        invalid          = Select(coordinate < width, invalid, one);
        index            = index * width + coordinate;
    }
    return Select(invalid < one, index, UInt(storage.count_));
}

/**
 * @brief Preserve the private initializer for the reverse pass, including through aliases.
 * @param shape Static row-major dimensions.
 * @param type Element format of the allocation.
 * @param clear Emit a zero fill at the declaration site.
 * @return Recorded thread-private handle.
 * @throws std::logic_error For invalid storage, shape or recording scope.
 */
Value AllocatePrivate(const ArrayShape& shape, ScalarType type, bool clear) {
    /*
     * Reserve words once per lane. Reuse the zero offset as the fill value
     * when a declaration executes again inside a loop.
     */
    auto&      recording = Detail::Recording::Current();
    const auto count     = Detail::ArrayElements(shape, type);
    const auto base      = recording.ReservePrivate(count * Detail::ElementWords(type));
    const auto zero      = UInt(0);
    if (clear) {
        ForRange(UInt(count * Detail::ElementWords(type)), [&](Value index) {
            recording.Append(Op::SPILL, "void", std::array{index, zero}, base);
        });
    }
    return recording.Keep(ArrayStorage{std::nullopt, base, zero, count, shape, type, clear}, zero);
}

}  // namespace

/**
 * @brief Reinterpret a single word without a numerical conversion.
 * @param value Source f32, i32 or u32 scalar.
 * @param type Target encoding.
 * @return A scalar with the same 32 bits.
 * @throws std::logic_error For invalid operands or unsupported types.
 */
Value Cast(Value value, ScalarType type) {
    if (Detail::IsTaggedInteger(value)) {
        if (Detail::IntegerTypeOf(value) != IntegerType::I32) {
            throw std::invalid_argument("Cast requires a 32-bit scalar");
        }
        value = LowWord(value);
    }
    const auto input = Detail::Recording::Current().Resolve(value).type_;
    if (input != "f32" && input != "u32") {
        throw std::logic_error("Cast requires a 32-bit scalar");
    }
    if (type == ScalarType::F32) {
        return input == "f32" ? value : AsFloat(value);
    }
    if (type == ScalarType::U32) {
        return input == "u32" ? value : AsUInt(value);
    }
    if (type == ScalarType::I32) {
        return Integer(IntegerType::I32, input == "u32" ? value : AsUInt(value));
    }
    throw std::invalid_argument("Unsupported cast target");
}

/**
 * @brief Allocate an uninitialized array in each thread.
 * @param shape One to four static, positive dimensions in row-major order.
 * @param type Element encoding.
 * @return Mutable handle valid in the declaring scope. Write each element before reading it.
 * @throws std::logic_error For invalid dimensions, type or recording.
 */
Value Empty(const ArrayShape& shape, ScalarType type) {
    return AllocatePrivate(shape, type, false);
}

/**
 * @brief Allocate and zero a thread-private array on each execution of the declaration.
 * @param shape One to four static, positive dimensions in row-major order.
 * @param type Element encoding.
 * @return Mutable handle valid in the declaring scope.
 * @throws std::logic_error For invalid dimensions, type or recording.
 */
Value Zeros(const ArrayShape& shape, ScalarType type) {
    return AllocatePrivate(shape, type, true);
}

/**
 * @brief Alias a fixed array, input, word table or atomic binding without copying data.
 * @param pointer Recording-local storage capability. Raw host addresses are not accepted.
 * @param shape One to four positive, static dimensions in row-major order.
 * @param type One slot per narrow scalar or two low-first slots per 64-bit scalar.
 * @param offset Optional unsigned offset in words from the start of the binding.
 * @return A scoped view. Private and atomic arrays allow writes. Inputs and tables are read-only.
 * @throws std::logic_error For invalid shapes, bindings or offsets.
 */
Value Array(Value pointer, const ArrayShape& shape, ScalarType type, std::optional<Value> offset) {
    auto&      recording = Detail::Recording::Current();
    const auto count     = Detail::ArrayElements(shape, type);
    if (offset && recording.Resolve(*offset).type_ != "u32") {
        throw std::invalid_argument("Array offset must be unsigned");
    }
    const auto   anchor = UInt(0);
    ArrayStorage view{pointer, 0, offset.value_or(anchor), count, shape, type};
    if (recording.IsObject(pointer)) {
        /*
         * Reinterpretations must stay inside the aliased view. A dynamic
         * offset here would require a per-access bound for every ancestor.
         */
        const auto  parent = recording.Recall<ArrayStorage>(pointer);
        const auto& start  = recording.Resolve(view.offset_);
        const auto  total  = parent.count_ * Detail::ElementWords(parent.type_);
        if (start.op_ != Op::UINT || start.data_ > total ||
            count * Detail::ElementWords(type) > total - start.data_) {
            throw std::invalid_argument("Array alias exceeds parent or has a dynamic suboffset");
        }
        view.binding_ = parent.binding_;
        if (!parent.binding_) {
            /*
             * The bound above also guarantees that the subrange stays
             * inside the original private allocation. Fold its base now.
             */
            view.zero_initialized_ = parent.zero_initialized_;
            view.base_             = parent.base_ + start.data_;
            view.offset_           = parent.offset_;
        } else if (start.data_ == 0) {
            view.offset_ = parent.offset_;
        } else {
            /*
             * A dynamic parent may already point beyond device storage.
             * An overflowing suboffset must never bring it back in range.
             */
            const auto sum = parent.offset_ + view.offset_;
            view.offset_   = Select(sum < parent.offset_, UInt(UINT32_MAX), sum);
        }
    } else {
        const auto kind = recording.Resolve(pointer).op_;
        if (kind != Op::INPUT && kind != Op::TABLE && kind != Op::ATOMIC_BUFFER) {
            throw std::invalid_argument("Expected a device array, table or atomic binding");
        }
    }
    return recording.Keep(view, anchor);
}

/**
 * @brief Write one row-major element, ignoring out-of-range coordinates.
 * @param array Mutable private array or atomic view.
 * @param coordinates Unsigned index per axis.
 * @param value Scalar matching the declared format. Each wide destination needs one writer.
 * @throws std::logic_error For invalid handles, rank, index or value types.
 */
void SetAt(Value array, std::initializer_list<Value> coordinates, Value value) {
    if (Detail::IsFabric(array)) {
        (void)AtomicExchange(array, coordinates, value);
        return;
    }
    array.Store(Offset(array, coordinates), value);
}

namespace Detail {

/**
 * @brief Distinguish scalar array views from other opaque handles.
 * @param handle Candidate value from the current recording.
 * @return True for a private array or a bounded binding alias.
 * @throws std::logic_error Outside a recording.
 */
bool IsArray(Value handle) {
    return Recording::Current().Holds<ArrayStorage>(handle);
}

/**
 * @brief Inspect static extents after validating scope.
 * @param handle Scoped array view.
 * @return Recorded extents in logical order.
 * @throws std::logic_error For invalid handles.
 */
ArrayShape ArrayDimensions(Value handle) {
    return Recording::Current().Recall<ArrayStorage>(handle).shape_;
}

/**
 * @brief Record the number of scalar elements in a bounded array.
 * @param handle Scoped array view.
 * @return Constant unsigned count.
 * @throws std::logic_error For invalid handles.
 */
Value ArraySize(Value handle) {
    return UInt(Recording::Current().Recall<ArrayStorage>(handle).count_);
}

/**
 * @brief Read a bounded array using logical coordinates.
 * @param handle Scoped array view.
 * @param coordinates One unsigned index per axis.
 * @return The requested scalar or zero outside the logical bounds.
 * @throws std::logic_error For invalid handles, rank or index types.
 */
Value ArrayAt(Value handle, std::initializer_list<Value> coordinates) {
    return handle[Offset(handle, coordinates)];
}

namespace {

/**
 * @brief Check a two-word access once before reading or writing either half.
 * @param storage Borrowed descriptor with exactly two words per logical element.
 * @param index Logical unsigned index.
 * @param use Recording callback receiving the checked first word address.
 * @throws std::logic_error For invalid bindings, indices or callback operations.
 */
void WithPair(const ArrayStorage& storage, Value index, const auto& use) {
    auto&       graph = Recording::Current();
    const auto& slot  = graph.Resolve(index);
    if (!storage.binding_ && slot.op_ == Op::UINT) {
        /*
         * Keep literal private accesses visible to backend register allocation.
         */
        if (slot.data_ < storage.count_) {
            use(UInt(2 * slot.data_));
        }
        return;
    }

    /*
     * A valid logical index cannot overflow on doubling. An overflowing
     * origin must not wrap around into a different part of the allocation.
     */
    const auto first = index << UInt(1);
    const auto valid = index < UInt(storage.count_);
    if (!storage.binding_) {
        If(valid, [&] { use(first); });
        return;
    }
    const auto binding = *storage.binding_;
    const auto length =
        graph.Resolve(binding).op_ == Op::INPUT ? Size(binding) : WordCount(binding);
    const auto address   = first + storage.offset_;
    const auto miss      = UInt(UINT32_MAX);
    const auto safe      = Select(valid, Select(address < first, miss, address), miss);
    const auto remaining = length - Min(length, safe);
    If(UInt(1) < remaining, [&] { use(safe); });
}

/**
 * @brief Read both halves of a wide array snapshot through a common bounds guard.
 * @param storage Borrowed two-word descriptor.
 * @param index Unsigned element offset.
 * @return Low-first typed value or zero if either word lies outside the binding.
 * @throws std::logic_error For invalid storage or recording.
 */
Value ReadPair(const ArrayStorage& storage, Value index) {
    auto&      graph = Recording::Current();
    const auto zero  = UInt(0);
    const auto low = Local(zero), high = Local(zero);
    WithPair(storage, index, [&](Value first) {
        /*
         * Preserve the full bit pattern even for NaNs and signed zeros.
         */
        const auto read = [&](Value at) {
            if (!storage.binding_) {
                return graph.Append(Op::RELOAD, "u32", std::array{at}, storage.base_);
            }
            const auto source = *storage.binding_;
            return graph.Resolve(source).op_ == Op::INPUT ? AsUInt(source[at])
                                                          : ReadWord(source, at);
        };
        low.Set(read(first));
        high.Set(read(first + UInt(1)));
    });
    return UnpackElement(storage.type_, low.Get(), high.Get());
}

}  // namespace

/**
 * @brief Load a private or bound element at a dynamic index.
 * @param handle Scoped array view.
 * @param index Unsigned flat index.
 * @return The typed snapshot, or zero if the access exceeds either bound.
 * @throws std::logic_error For invalid array or index handles.
 */
Value ArrayLoad(Value handle, Value index) {
    auto&      recording = Recording::Current();
    const auto storage   = recording.Recall<ArrayStorage>(handle);
    if (ElementWords(storage.type_) == 2) {
        return ReadPair(storage, index);
    }
    if (!storage.binding_ && recording.Resolve(index).op_ == Op::UINT) {
        const auto word =
            recording.Resolve(index).data_ < storage.count_
                ? recording.Append(Op::RELOAD, "u32", std::array{index}, storage.base_)
                : UInt(0);
        return UnpackElement(storage.type_, word);
    }
    const auto valid = index < UInt(storage.count_);
    if (storage.binding_) {
        /*
         * Detect overflow before selecting the invalid address. The original
         * binding applies its own length check independently of this view.
         */
        const auto address = storage.offset_ + index;
        const auto miss    = UInt(UINT32_MAX);
        const auto at      = Select(valid, Select(address < index, miss, address), miss);
        const auto binding = *storage.binding_;
        if (recording.Resolve(binding).op_ == Op::INPUT) {
            const auto value = binding[at];
            return storage.type_ == ScalarType::F32 ? value
                                                    : UnpackElement(storage.type_, AsUInt(value));
        }
        return UnpackElement(storage.type_, ReadWord(binding, at));
    }

    /*
     * Guard the load itself. Redirecting an invalid read to slot zero
     * could otherwise read an uninitialized word of an empty array.
     */
    const auto word = Local(UInt(0));
    If(valid,
       [&] { word.Set(recording.Append(Op::RELOAD, "u32", std::array{index}, storage.base_)); });
    return UnpackElement(storage.type_, word.Get());
}

/**
 * @brief Write a disjoint element when both bounds permit it.
 * @param handle Mutable array handle.
 * @param index Unsigned flat index.
 * @param value Scalar matching the element representation.
 * @throws std::logic_error For invalid handles, type mismatch or a read-only view.
 */
void ArrayStore(Value handle, Value index, Value value) {
    auto&      recording = Recording::Current();
    const auto storage   = recording.Recall<ArrayStorage>(handle);
    CheckElement(value, storage.type_);
    if (storage.binding_ && recording.Resolve(*storage.binding_).op_ != Op::ATOMIC_BUFFER) {
        throw std::logic_error("Cannot write through a read-only array alias");
    }
    const auto words = PackElement(storage.type_, value);
    if (ElementWords(storage.type_) == 2) {
        /*
         * Each lane must own its destination. Two word writes do not provide
         * a single atomic 64-bit transaction.
         */
        WithPair(storage, index, [&](Value first) {
            const auto second = first + UInt(1);
            if (storage.binding_) {
                (void)AtomicExchange(*storage.binding_, first, words[0]);
                (void)AtomicExchange(*storage.binding_, second, words[1]);
            } else {
                recording.Append(Op::SPILL, "void", std::array{first, words[0]}, storage.base_);
                recording.Append(Op::SPILL, "void", std::array{second, words[1]}, storage.base_);
            }
        });
        return;
    }
    const auto word = words[0];
    if (!storage.binding_ && recording.Resolve(index).op_ == Op::UINT) {
        if (recording.Resolve(index).data_ < storage.count_) {
            recording.Append(Op::SPILL, "void", std::array{index, word}, storage.base_);
        }
        return;
    }
    If(index < UInt(storage.count_), [&] {
        if (storage.binding_) {
            const auto address = storage.offset_ + index;
            const auto safe    = Select(address < index, UInt(UINT32_MAX), address);
            (void)AtomicExchange(*storage.binding_, safe, word);
        } else {
            recording.Append(Op::SPILL, "void", std::array{index, word}, storage.base_);
        }
    });
}

}  // namespace Detail

}  // namespace XOS::Parallix
