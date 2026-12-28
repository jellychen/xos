/**
 * @file builder.cc
 * @brief Validate explicit operation lists and lower them into the shared typed graph.
 */

#include "builder.h"

#include "recording.h"
#include "../nodes/array-storage.h"
#include "../nodes/atomic.h"
#include "../nodes/float16.h"
#include "../nodes/float64.h"
#include "../nodes/gradient.h"
#include "../nodes/index.h"
#include "../nodes/linear.h"
#include "../nodes/scalar.h"
#include "../nodes/warp.h"

#include <array>
#include <bit>
#include <stdexcept>
#include <unordered_map>
#include <utility>

namespace XOS::Parallix::IR {
namespace {

/**
 * @brief Check the input count before accessing any positional operand.
 * @param op Frontend opcode.
 * @return Required arity for fixed operations.
 * @throws std::invalid_argument For internal instructions and unknown opcodes.
 */
std::size_t Arity(Op op) {
    switch (op) {
    case Op::WHILE:
    case Op::LOOP:
    case Op::END:
    case Op::TABLE:
    case Op::ATOMIC_BUFFER:
    case Op::TID:
    case Op::COUNT:
    case Op::BLOCK_DIM:
    case Op::INPUT:
    case Op::PARAM:
    case Op::BUFFER:
    case Op::LITERAL:
    case Op::UINT:          return 0;
    case Op::IF:
    case Op::TEST:
    case Op::TABLE_SIZE:
    case Op::NEG:
    case Op::ABS:
    case Op::SQRT:
    case Op::SIN:
    case Op::COS:
    case Op::TAN:
    case Op::ASIN:
    case Op::ACOS:
    case Op::ATAN:
    case Op::SINH:
    case Op::COSH:
    case Op::TANH:
    case Op::TRUNC:
    case Op::CEIL:
    case Op::FLOOR:
    case Op::CBRT:
    case Op::ERF:
    case Op::ERFC:
    case Op::ERFINV:
    case Op::ERFCINV:
    case Op::EXP:
    case Op::LOG:
    case Op::LOG2:
    case Op::LOG10:
    case Op::AS_FLOAT:
    case Op::AS_UINT:
    case Op::TO_UINT:
    case Op::CAST:
    case Op::LOCAL:
    case Op::GET:           return 1;
    case Op::READ_WORD:
    case Op::ADD:
    case Op::SUB:
    case Op::MUL:
    case Op::DIV:
    case Op::REM:
    case Op::MIN:
    case Op::MAX:
    case Op::ATAN2:
    case Op::POW:
    case Op::BIT_AND:
    case Op::BIT_OR:
    case Op::BIT_XOR:
    case Op::SHL:
    case Op::SHR:
    case Op::LT:
    case Op::LE:
    case Op::SET:           return 2;
    case Op::SELECT:
    case Op::FMA:           return 3;
    default:                throw std::invalid_argument("Unsupported frontend opcode");
    }
}

/**
 * @brief Keep projections out of the executable graph and retain one expansion per call.
 */
using Results = std::unordered_map<std::size_t, std::vector<Value>>;

/**
 * @brief Expand a checked multi-result call while derivative rules are live.
 * @param name Native operation or derivative request.
 * @param args Output, optional seed and targets for derivatives, otherwise native inputs.
 * @param count Expected number of projections.
 * @return Ordered component handles.
 * @throws std::invalid_argument For invalid shapes, arity or projection counts.
 */
std::vector<Value> Expand(std::string_view name, std::span<const Value> args, std::size_t count) {
    if (name == "components") {
        if (args.size() != 1) {
            throw std::invalid_argument("Expected one shaped value");
        }
        auto elements = Components(args.front());
        if (elements.size() != count) {
            throw std::invalid_argument("Incorrect shaped component count");
        }
        return elements;
    }
    if (name == "gradients" || name == "vjp") {
        const auto offset = name == "vjp" ? 2u : 1u;
        if ((!count && offset == 1) || args.size() < offset || args.size() - offset != count) {
            throw std::invalid_argument("Gradient target count mismatch");
        }
        const auto targets = args.subspan(offset);
        return offset == 2 ? Gradients(args[0], targets, args[1]) : Gradients(args[0], targets);
    }
    return Warp::ApplyComponents(name, args, count);
}

/**
 * @brief Resolve attributes of shaped bindings and exact word conversions.
 * @param instruction Checked references with an explicit scalar encoding.
 * @param values Earlier graph handles in source order.
 * @return Typed storage, an alias, a scalar or one raw word.
 * @throws std::invalid_argument For conflicting metadata or malformed layouts.
 */
Value Typed(const Instruction& instruction, std::span<const Value> values) {
    const auto  type  = *instruction.element_;
    const auto& shape = instruction.shape_;
    const auto& ids   = instruction.inputs_;
    const auto& name  = instruction.name_;
    const auto  arg   = [&](std::size_t i) { return values[ids[i]]; };
    const auto  width = Detail::ElementWords(type);
    if (instruction.results_ ||
        (instruction.bits_ && (instruction.op_ != Op::CALL || name != "word"))) {
        throw std::invalid_argument("Unexpected typed instruction attributes");
    }
    if (instruction.op_ == Op::ATOMIC_BUFFER && ids.empty()) {
        return AtomicBuffer(name, shape, type);
    }
    if (instruction.op_ != Op::CALL) {
        throw std::invalid_argument("Unexpected scalar encoding");
    }
    if (!shape.empty()) {
        if (name == "zeros" && ids.empty()) {
            return Zeros(shape, type);
        }
        if (name == "empty" && ids.empty()) {
            return Empty(shape, type);
        }
        if (name == "array" && (ids.size() == 1 || ids.size() == 2)) {
            return Array(
                arg(0), shape, type, ids.size() == 2 ? std::optional{arg(1)} : std::nullopt);
        }
    } else if (name == "from_words" && ids.size() == width) {
        for (auto id : ids) {
            if (Detail::Recording::Current().Resolve(values[id]).type_ != "u32") {
                throw std::invalid_argument("Expected unsigned storage words");
            }
        }
        return Detail::UnpackElement(type, arg(0), width == 2 ? arg(1) : Value{});
    } else if (name == "word" && ids.size() == 1 && instruction.bits_ < width) {
        Detail::CheckElement(arg(0), type);
        return Detail::PackElement(type, arg(0))[instruction.bits_];
    }
    throw std::invalid_argument("Invalid typed operation or shape");
}

/**
 * @brief Lower one checked source operation through the common typed node factories.
 * @param instruction Operation with graph-local IDs.
 * @param values Already recorded results, excluding effects as valid operands.
 * @param results Component lists indexed by source instruction.
 * @param args Scratch storage shared by successive calls in one recording.
 * @return Recorded result or an empty handle for an effect or component list.
 * @throws std::logic_error For malformed operands, attributes or invalid signatures.
 */
Value Lower(
    const Instruction&     instruction,
    std::span<const Value> values,
    Results&               results,
    std::vector<Value>&    args) {
    const auto  op    = instruction.op_;
    const auto& ids   = instruction.inputs_;
    const auto& name  = instruction.name_;
    const bool  named = op == Op::INPUT || op == Op::BUFFER || op == Op::PARAM || op == Op::TABLE ||
                        op == Op::ATOMIC_BUFFER || op == Op::CALL;
    if (!instruction.element_ && !instruction.shape_.empty()) {
        throw std::invalid_argument("Missing array element type");
    }
    const auto indexed = op == Op::CALL && name == "indexed_atomic";
    const auto word    = op == Op::CALL && name == "word" && instruction.element_;
    if (instruction.element_ && op != Op::ATOMIC_BUFFER && op != Op::CALL) {
        throw std::invalid_argument("Unexpected scalar encoding");
    }
    if (instruction.results_ && op != Op::CALL) {
        throw std::invalid_argument("Only a call can declare results");
    }
    if (op == Op::RESULT) {
        if (!name.empty() || ids.size() != 1) {
            throw std::invalid_argument("Expected one multi-result producer");
        }
        const auto it = results.find(ids.front());
        if (it == results.end() || instruction.bits_ >= it->second.size()) {
            throw std::invalid_argument("Invalid result projection");
        }
        return it->second[instruction.bits_];
    }
    if (named != !name.empty() || (instruction.bits_ && op != Op::LITERAL && op != Op::UINT &&
                                   op != Op::ATOMIC_BUFFER && !indexed && !word)) {
        throw std::invalid_argument("Unexpected or missing IR attribute");
    }
    if (op == Op::ATOMIC_LOAD || op == Op::LOAD || op == Op::STORE) {
        const auto minimum = op == Op::STORE ? 3u : 2u;
        if (ids.size() < minimum || ids.size() > minimum + 3) {
            throw std::invalid_argument("Expected one to four coordinates");
        }
    } else if (op != Op::CALL && ids.size() != Arity(op)) {
        throw std::invalid_argument("Wrong operand count");
    }
    for (auto id : ids) {
        if (id >= values.size() || !values[id].recording_) {
            throw std::invalid_argument("Expected an earlier value, not a write or forward edge");
        }
    }
    const auto arg = [&](std::size_t i) { return values[ids[i]]; };
    if (instruction.element_) {
        return Typed(instruction, values);
    }
    if (indexed) {
        if (ids.size() != 2 || instruction.results_) {
            throw std::invalid_argument("Expected atomic storage and an index table");
        }
        return IndexedAtomic(arg(0), arg(1), instruction.bits_);
    }
    switch (op) {
    case Op::IF: {
        const auto condition = arg(0);
        Detail::Recording::Current().BeginRegion(op, {&condition, 1});
        return {};
    }
    case Op::WHILE:         Detail::Recording::Current().BeginRegion(op, {}); return {};
    case Op::TEST:          Detail::Recording::Current().TestRegion(arg(0)); return {};
    case Op::LOOP:          return Detail::Recording::Current().BeginRegion(op, {});
    case Op::END:           Detail::Recording::Current().EndRegion(); return {};
    case Op::TABLE:         return Table(name);
    case Op::ATOMIC_BUFFER: return AtomicBuffer(name, instruction.bits_);
    case Op::TABLE_SIZE:    return WordCount(arg(0));
    case Op::READ_WORD:     return ReadWord(arg(0), arg(1));
    case Op::ATOMIC_LOAD:   {
        std::array<Value, 4> indices;
        for (std::size_t i = 1; i < ids.size(); ++i) {
            indices[i - 1] = arg(i);
        }
        return AtomicLoad(arg(0), std::span(indices).first(ids.size() - 1));
    }
    case Op::INPUT:     return Input(name);
    case Op::BUFFER:    return Buffer(name);
    case Op::PARAM:     return Param(name);
    case Op::UINT:      return UInt(instruction.bits_);
    case Op::LITERAL:   return Constant(std::bit_cast<float>(instruction.bits_));
    case Op::BLOCK_DIM: return BlockDim();
    case Op::TO_UINT:   return ToUInt(arg(0));
    case Op::LOG10:     return Log10(arg(0));
    case Op::SELECT:    return Select(arg(0), arg(1), arg(2));
    case Op::LOAD:
        switch (ids.size()) {
        case 2:  return arg(0)[arg(1)];
        case 3:  return At(arg(0), {arg(1), arg(2)});
        case 4:  return At(arg(0), {arg(1), arg(2), arg(3)});
        default: return At(arg(0), {arg(1), arg(2), arg(3), arg(4)});
        }
    case Op::STORE:
        switch (ids.size()) {
        case 3:  arg(0).Store(arg(1), arg(2)); break;
        case 4:  SetAt(arg(0), {arg(1), arg(2)}, arg(3)); break;
        case 5:  SetAt(arg(0), {arg(1), arg(2), arg(3)}, arg(4)); break;
        default: SetAt(arg(0), {arg(1), arg(2), arg(3), arg(4)}, arg(5)); break;
        }
        return {};
    case Op::SET:  arg(0).Set(arg(1)); return {};
    case Op::CALL: {
        /*
         * A derivative is built while the high-level rules are still live.
         * Named operations use the same overload resolution as C++ callers.
         */
        if (!instruction.results_ &&
            (name == "float16" || name == "bfloat16" || name == "float32" || name == "float64")) {
            if (ids.size() != 1) {
                throw std::invalid_argument("Expected one conversion operand");
            }
            if (name == "float16") {
                return Float16(arg(0));
            }
            if (name == "bfloat16") {
                return BFloat16(arg(0));
            }
            if (name == "float64") {
                return Float64(arg(0));
            }
            const auto& context = Detail::Recording::Current();
            if (!context.IsObject(arg(0)) && context.Resolve(arg(0)).type_ == "f32") {
                return arg(0);
            }
            return Float(arg(0));
        }
        if (!instruction.results_ && name.starts_with("atomic_grad_")) {
            if (ids.size() < 4 || ids.size() > 7) {
                throw std::invalid_argument("Expected storage, coordinates, operand and seed");
            }
            constexpr std::array names{
                "atomic_grad_add", "atomic_grad_sub", "atomic_grad_min", "atomic_grad_max"};
            constexpr std::array kinds{AtomicOp::ADD, AtomicOp::SUB, AtomicOp::MIN, AtomicOp::MAX};
            std::array<Value, 4> coordinates;
            const auto           rank = ids.size() - 3;
            for (std::size_t i = 0; i < rank; ++i) {
                coordinates[i] = arg(i + 1);
            }
            for (std::size_t i = 0; i < names.size(); ++i) {
                if (names[i] == name) {
                    return AtomicGrad(
                        kinds[i],
                        arg(0),
                        std::span(coordinates).first(rank),
                        arg(rank + 1),
                        arg(rank + 2));
                }
            }
            throw std::invalid_argument("Unsupported atomic gradient");
        }
        if (!instruction.results_ && name == "grad") {
            if (ids.size() == 2) {
                return Grad(arg(0), arg(1));
            }
            if (ids.size() == 3) {
                return Grad(arg(0), arg(1), arg(2));
            }
            throw std::invalid_argument("Expected output, input and optional gradient seed");
        }
        /*
         * Calls consume their argument spans synchronously. Reuse capacity
         * across calls and never share handles between recordings.
         */
        args.clear();
        args.reserve(ids.size());
        for (auto id : ids) {
            args.push_back(values[id]);
        }
        if (!instruction.results_) {
            return Warp::Apply(name, args);
        }
        auto components = Expand(name, args, *instruction.results_);
        if (!components.empty()) {
            results.emplace(values.size(), std::move(components));
        }
        return {};
    }
    default: break;
    }

    /*
     * Emit only verified fixed arities. Bindings, side effects and library
     * operations have already been handled by their public factories.
     */
    switch (ids.size()) {
    case 0:  return Detail::Emit(op, {});
    case 1:  return Detail::Emit(op, {arg(0)});
    case 2:  return Detail::Emit(op, {arg(0), arg(1)});
    default: return Detail::Emit(op, {arg(0), arg(1), arg(2)});
    }
}

}  // namespace

/**
 * @brief Validate explicit edges and record a kernel using a fresh local value table.
 * @param instructions Ordered source data borrowed only during this call.
 * @param options Per-kernel recording and optimization policy.
 * @return Owned executable graph with no reference to the input list.
 * @throws std::logic_error For invalid instructions, types or missing observable effects.
 */
Kernel Compile(std::span<const Instruction> instructions, KernelOptions options) {
    const auto record = [&] {
        Results            results;
        std::vector<Value> values, args;
        values.reserve(instructions.size());
        /*
         * Only scoped sources need lifetime tracking. Pop each index
         * once, even for deep nesting. Explicit IDs must not escape
         * through aliases, folded conversions or multi-result calls.
         */
        std::vector<std::size_t> scoped;
        for (const auto& op : instructions) {
            const auto index = values.size();
            try {
                values.push_back(Lower(op, values, results, args));
            } catch (const std::logic_error& error) {
                throw std::invalid_argument(
                    "IR instruction " + std::to_string(index) + " " + error.what());
            }
            const auto opens = [](Op kind) {
                return kind == Op::IF || kind == Op::WHILE || kind == Op::LOOP;
            };
            if (op.op_ == Op::END) {
                while (!scoped.empty()) {
                    const auto id = scoped.back();
                    scoped.pop_back();
                    values[id] = {};
                    if (instructions[id].results_) {
                        results.erase(id);
                    }
                    if (opens(instructions[id].op_)) {
                        break;
                    }
                }
            } else if (!scoped.empty() || opens(op.op_)) {
                scoped.push_back(index);
            }
        }
        if (!scoped.empty()) {
            throw std::invalid_argument(
                "Unclosed region at IR instruction " + std::to_string(scoped.front()));
        }
    };
    return Kernel(record, options);
}

/**
 * @brief Append an owned operation after checking its backward references.
 * @param instruction Declaration, value producer or effect.
 * @return Stable zero-based source index.
 * @throws std::length_error If the identifier space is exhausted.
 * @throws std::invalid_argument For forward or unknown edges.
 */
Id Builder::Add(Instruction instruction) {
    if (instructions_.size() >= UINT32_MAX) {
        throw std::length_error("Too many IR instructions");
    }
    const auto index = static_cast<Id>(instructions_.size());
    for (auto input : instruction.inputs_) {
        if (input >= index) {
            throw std::invalid_argument("Unknown IR value");
        }
    }
    instructions_.push_back(std::move(instruction));
    return index;
}

/**
 * @brief Record an exact binary32 literal without decimal conversion.
 * @param value Literal checked for finiteness during compilation.
 * @return Graph-local value index.
 * @throws std::length_error If the identifier space is exhausted.
 */
Id Builder::Float(float value) {
    return Add({.op_ = Op::LITERAL, .bits_ = std::bit_cast<std::uint32_t>(value)});
}

/**
 * @brief Append an unsigned word without passing through floating-point arithmetic.
 * @param value Unsigned source bits.
 * @return Graph-local value index.
 * @throws std::length_error If the identifier space is exhausted.
 */
Id Builder::UInt(std::uint32_t value) {
    return Add({.op_ = Op::UINT, .bits_ = value});
}

/**
 * @brief Declare a named atomic allocation measured in unsigned words.
 * @param name Unique binding name.
 * @param count Positive word count, independent of the launch size.
 * @return Graph-local storage handle.
 * @throws std::invalid_argument For an empty name or zero length.
 */
Id Builder::AtomicBuffer(std::string name, std::uint32_t count) {
    if (name.empty() || !count) {
        throw std::invalid_argument("Expected a named nonempty atomic buffer");
    }
    return Add({Op::ATOMIC_BUFFER, {}, std::move(name), count});
}

/**
 * @brief Declare a typed atomic array with one word per element.
 * @param name Unique binding name.
 * @param shape One to four logical extents in row-major order.
 * @param type Scalar encoding occupying at most 32 bits.
 * @return Graph-local array handle.
 * @throws std::invalid_argument For a missing name, invalid layout or wide element.
 */
Id Builder::AtomicBuffer(std::string name, ArrayShape shape, ScalarType type) {
    if (name.empty() || Detail::ElementWords(type) != 1) {
        throw std::invalid_argument("Expected a named single-word atomic array");
    }
    (void)Detail::ArrayElements(shape, type);
    return Add({Op::ATOMIC_BUFFER, {}, std::move(name), 0, {}, type, std::move(shape)});
}

/**
 * @brief Redirect one logical axis through an unsigned index table.
 * @param target Atomic storage or existing view.
 * @param table Graph-local table binding.
 * @param axis Zero-based logical axis.
 * @return A non-owning graph alias of the original storage.
 * @throws std::invalid_argument For forward references or an invalid axis.
 */
Id Builder::IndexedAtomic(Id target, Id table, unsigned axis) {
    if (axis >= 4) {
        throw std::invalid_argument("Invalid atomic axis");
    }
    return Add({
        Op::CALL, {target, table},
         "indexed_atomic", axis
    });
}

/**
 * @brief Alias an existing binding without copying device data.
 * @param storage Source binding or fixed array.
 * @param shape One to four positive extents.
 * @param type Element encoding.
 * @param offset Optional graph ID of a dynamic word offset.
 * @return Scoped array handle.
 * @throws std::invalid_argument For forward references or an invalid shape.
 */
Id Builder::Array(Id storage, ArrayShape shape, ScalarType type, std::optional<Id> offset) {
    (void)Detail::ArrayElements(shape, type);
    Instruction view{Op::CALL, {storage}, "array", 0, {}, type, std::move(shape)};
    if (offset) {
        view.inputs_.push_back(*offset);
    }
    return Add(std::move(view));
}

/**
 * @brief Create a zero-filled array private to one thread.
 * @param shape One to four positive extents.
 * @param type Element encoding.
 * @return Scoped mutable array handle.
 * @throws std::invalid_argument For invalid dimensions or word counts.
 */
Id Builder::Zeros(ArrayShape shape, ScalarType type) {
    (void)Detail::ArrayElements(shape, type);
    return Add({Op::CALL, {}, "zeros", 0, {}, type, std::move(shape)});
}

/**
 * @brief Interpret low-first storage words using a precise scalar encoding.
 * @param type Desired scalar format.
 * @param low Unsigned low word ID.
 * @param high Unsigned high word ID required only for 64-bit formats.
 * @return Typed scalar handle.
 * @throws std::invalid_argument For forward references or mismatched widths.
 */
Id Builder::FromWords(ScalarType type, Id low, std::optional<Id> high) {
    if ((Detail::ElementWords(type) == 2) != high.has_value()) {
        throw std::invalid_argument("Mismatched scalar word count");
    }
    Instruction decode{Op::CALL, {low}, "from_words", 0, {}, type};
    if (high) {
        decode.inputs_.push_back(*high);
    }
    return Add(std::move(decode));
}

/**
 * @brief Extract an unsigned storage word without arithmetic conversion.
 * @param type Expected scalar format.
 * @param value Source scalar ID.
 * @param index Zero for the low word or one for the high word.
 * @return Unsigned 32-bit scalar handle.
 * @throws std::invalid_argument For forward references or an invalid index.
 */
Id Builder::Word(ScalarType type, Id value, unsigned index) {
    if (index >= Detail::ElementWords(type)) {
        throw std::invalid_argument("Invalid scalar word index");
    }
    return Add({Op::CALL, {value}, "word", index, {}, type});
}

/**
 * @brief Invoke a named operation or declare a group of flat results.
 * @param name Unqualified operation name.
 * @param inputs Earlier operands in argument order.
 * @param results Expected component count, zero for an effect or omitted for a single handle.
 * @return Source ID for direct use or projection with Result.
 * @throws std::invalid_argument For a forward reference or an empty name.
 */
Id Builder::Call(std::string name, std::vector<Id> inputs, std::optional<std::uint32_t> results) {
    if (name.empty()) {
        throw std::invalid_argument("Missing operation name");
    }
    return Add({Op::CALL, std::move(inputs), std::move(name), 0, results});
}

/**
 * @brief Select one member of a multi-result call without repeating the operation.
 * @param call Earlier call with a declared result count.
 * @param index Zero-based result index.
 * @return ID of the projected value.
 * @throws std::invalid_argument For a missing call or invalid component.
 */
Id Builder::Result(Id call, std::uint32_t index) {
    if (call >= instructions_.size() || instructions_[call].op_ != Op::CALL ||
        index >= instructions_[call].results_.value_or(0)) {
        throw std::invalid_argument("Invalid result projection");
    }
    return Add({Op::RESULT, {call}, {}, index});
}

/**
 * @brief Project a shaped handle into row-major scalar IDs without reissuing its producer.
 * @param value Earlier vector, quaternion, transform or matrix.
 * @param count Expected component count, checked at compilation.
 * @return Ordered scalar IDs.
 * @throws std::invalid_argument For an invalid reference or zero count.
 * @throws std::length_error If the source ID space is exhausted.
 */
std::vector<Id> Builder::Components(Id value, std::uint32_t count) {
    if (!count) {
        throw std::invalid_argument("Expected a nonempty shape");
    }
    if (count >= UINT32_MAX - instructions_.size()) {
        throw std::length_error("Too many components");
    }
    const auto      group = Call("components", {value}, count);
    std::vector<Id> ids;
    ids.reserve(count);
    for (std::uint32_t i = 0; i < count; ++i) {
        ids.push_back(Result(group, i));
    }
    return ids;
}

/**
 * @brief Request all input gradients in a single reverse traversal.
 * @param output Differentiable expression.
 * @param inputs Ordered differentiation targets.
 * @param seed Matching cotangent, required for a floating output with no targets.
 * @return One ID per input in the supplied order.
 * @throws std::invalid_argument For invalid references or missing targets without a seed.
 * @throws std::length_error For an exhausted ID space.
 */
std::vector<Id> Builder::Gradients(Id output, std::span<const Id> inputs, std::optional<Id> seed) {
    if (inputs.empty() && !seed) {
        throw std::invalid_argument("Expected gradient targets or an explicit seed");
    }
    if (inputs.size() >= UINT32_MAX - instructions_.size()) {
        throw std::length_error("Too many gradient targets");
    }
    Instruction request{Op::CALL, {output}, seed ? "vjp" : "gradients"};
    request.results_ = static_cast<std::uint32_t>(inputs.size());
    if (seed) {
        request.inputs_.push_back(*seed);
    }
    request.inputs_.insert(request.inputs_.end(), inputs.begin(), inputs.end());
    const auto      call = Add(std::move(request));
    std::vector<Id> projections;
    projections.reserve(inputs.size());
    for (std::uint32_t i = 0; i < inputs.size(); ++i) {
        projections.push_back(Result(call, i));
    }
    return projections;
}

}  // namespace XOS::Parallix::IR
