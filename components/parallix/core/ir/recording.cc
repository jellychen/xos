/**
 * @file recording.cc
 * @brief Validate typed operations and maintain lexical scopes.
 */

#include "recording.h"

#include "angles.h"
#include "../dispatch.h"
#include "elementary.h"
#include "opt/optimize.h"
#include "gaussian.h"
#include "guarded.h"
#include "../host-angle.h"
#include "../nodes/atomic.h"
#include "../nodes/index.h"
#include "../nodes/float16-access.h"
#include "../nodes/float64-access.h"
#include "float64-lowering.h"
#include "../nodes/integer-access.h"
#include "../nodes/linear-access.h"
#include "../nodes/scalar.h"
#include "../nodes/tile-access.h"
#include "../view-layout.h"

#include <array>
#include <numbers>
#include <optional>
#include <algorithm>
#include <atomic>
#include <bit>
#include <cmath>
#include <stdexcept>
#include <utility>

namespace XOS::Parallix::Detail {

namespace {
/**
 * @brief Check the raw word layout shared by native and portable binary64 lowering.
 * @param nodes Completed program in insertion order.
 * @param pc Position of a binary64 call.
 * @throws std::logic_error For a wrong arity, operand type or result projection.
 */
void CheckDoubleCall(std::span<const Node> nodes, std::size_t pc) {
    /*
     * Every backend consumes both result words immediately after the call.
     * Validate the layout once while the recording is still mutable.
     */
    const auto& call = nodes[pc];
    const auto  op   = static_cast<Op>(call.data_ & ~kPairedDoubleAngle);
    if ((call.data_ & kPairedDoubleAngle) && op != Op::COS && op != Op::SIN) {
        throw std::logic_error("Expected a paired binary64 sine or cosine");
    }
    unsigned width = 2;
    switch (op) {
    case Op::ADD:
    case Op::SUB:
    case Op::MUL:
    case Op::DIV:
    case Op::REM:
    case Op::POW:
    case Op::ATAN2:   width = 4; break;
    case Op::FMA:     width = 6; break;
    case Op::ACOS:
    case Op::ASIN:
    case Op::ATAN:
    case Op::CBRT:
    case Op::COS:
    case Op::COSH:
    case Op::ERF:
    case Op::ERFC:
    case Op::ERFINV:
    case Op::ERFCINV:
    case Op::EXP:
    case Op::LOG:
    case Op::LOG10:
    case Op::LOG2:
    case Op::SIN:
    case Op::SINH:
    case Op::SQRT:
    case Op::TAN:
    case Op::TANH:    break;
    default:          throw std::logic_error("Unknown binary64 operator");
    }
    if (call.inputs_.size() != width || nodes.size() - pc < 3) {
        throw std::logic_error("Incomplete binary64 call");
    }
    for (const auto id : call.inputs_) {
        if (id >= pc || nodes[id].type_ != "u32") {
            throw std::logic_error("Invalid binary64 operand");
        }
    }
    for (unsigned i = 0; i < 2; ++i) {
        const auto& word = nodes[pc + 1 + i];
        if (word.op_ != Op::RESULT || word.type_ != "u32" || word.data_ != i ||
            word.block_ != call.block_ || word.inputs_.size() != 1 || word.inputs_.front() != pc) {
            throw std::logic_error("Invalid binary64 result projection");
        }
    }
}

/**
 * @brief Resolve a typed floating value to its chronological instruction.
 * @param value Flattened floating-point snapshot.
 * @return Scalar ID, including the storage word of a narrow expression.
 * @throws std::logic_error For a mutable or expired narrow handle.
 */
std::size_t Anchor(Value value) {
    if (IsFloat64(value)) {
        return Bits64(value)[1].index_;
    }
    return IsFloat16(value) ? Bits16(value).index_ : value.index_;
}

/*
 * A process-wide token also rejects stale handles exchanged between threads.
 */
std::atomic<std::uint64_t> nextToken{1};
thread_local Recording*    active = nullptr;

/**
 * @brief Order binary32 values using unsigned comparisons without flushing subnormals.
 * @param bits Original binary32 encoding interpreted as a u32.
 * @return Increasing key with both encodings of zero mapped to the same point.
 * @throws std::logic_error For invalid integer operands or recording scopes.
 */
Value OrderKey(Value bits) {
    const auto sign = UInt(0x80000000u);
    return Select(bits < sign, bits + sign, UInt(0) - bits);
}
}

/**
 * @brief Activate an isolated recording.
 * @param math Scalar math policy of this recording.
 * @param blockSize Threads per group or empty for automatic selection.
 * @throws std::invalid_argument For an unknown policy or invalid block size.
 */
Recording::Recording(MathMode math, std::optional<std::int64_t> blockSize)
    : previous_(active), token_(nextToken.fetch_add(1, std::memory_order_relaxed)) {
    if (math != MathMode::PORTABLE && math != MathMode::WARP_CPU) {
        throw std::invalid_argument("Unknown scalar math policy");
    }
    if (blockSize) {
        /*
         * Warp resolves a nonpositive cooperative width to its default
         * before testing the CPU launch limit. Keep omission distinct.
         */
        if (*blockSize > 1024) {
            throw std::invalid_argument("Block size exceeds 1024 threads");
        }
        kernel_.block_size_ = *blockSize <= 0 ? 256u : static_cast<std::uint32_t>(*blockSize);
    }
    kernel_.math_ = math;
    active        = this;
}

/**
 * @brief Restore the parent recording.
 */
Recording::~Recording() {
    active = previous_;
}

/**
 * @brief Access the innermost active recording.
 * @return Active context for this thread.
 * @throws std::logic_error Outside a kernel builder.
 */
Recording& Recording::Current() {
    if (!active) {
        throw std::logic_error("Parallix node used outside Kernel recording");
    }
    return *active;
}

namespace {
/**
 * @brief Identify user arithmetic that may discard an input NaN payload.
 * @param node Instruction before portable math expansion.
 * @return True for elementary floating binary arithmetic.
 */
bool PreservesPayload(const Node& node) noexcept {
    return node.type_ == "f32" && (node.op_ == Op::ADD || node.op_ == Op::SUB ||
                                   node.op_ == Op::MUL || node.op_ == Op::DIV);
}
}

/**
 * @brief Freeze the primal part of a pure scalar map before recording its reverse pass.
 * @param result Lane expression belonging to this recording.
 * @return Independent forward kernel with one dense output.
 * @throws std::logic_error For an invalid expression, region or side effect.
 */
Kernel Recording::Forward(Value result) {
    if (block_ || has_effect_ || Resolve(result).type_ != "f32" ||
        prints_.size() != kernel_.diagnostics_.size()) {
        throw std::logic_error("Tape requires a pure float expression");
    }

    /*
     * Keep the original expression and its analytic pullbacks live for
     * differentiation. Only the copied primal receives the output store.
     */
    watch_prints_  = false;
    replay_prints_ = !prints_.empty();
    Recording target(kernel_.math_);
    target.kernel_            = kernel_;
    target.diagnostic_buffer_ = diagnostic_buffer_;
    target.gradual_           = gradual_;
    Buffer("output").Store(Tid(), Value{target.token_, result.index_});
    return target.Finish();
}

/**
 * @brief Transfer a nonempty, balanced program to its caller.
 * @param optimize Enable optional passes on the lowered graph.
 * @return Frozen instructions and owned signatures.
 * @throws std::logic_error For an incomplete recording.
 */
Kernel Recording::Finish(bool optimize) {
    if (block_ || (!has_effect_ && kernel_.diagnostics_.empty())) {
        throw std::logic_error("Kernel needs closed regions and an observable effect");
    }
    /*
     * A scalar Warp CPU launch reports one lane. A program that never
     * observes its width can retain the wider native scheduling unit.
     * Defer this decision until later tile operations are known.
     */
    if (!kernel_.block_size_) {
        const auto observes = std::ranges::any_of(
            kernel_.Nodes(), [](const Node& node) { return node.op_ == Op::BLOCK_DIM; });
        kernel_.block_size_ = observes ? 1u : kGroupSize;
    }
    if (!kernel_.collective_) {
        /*
         * A tile used only for its shape has no runtime storage.
         */
        kernel_.group_words_ = 0;
    }

    /*
     * User bindings may have been declared after the first message.
     * Place the internal slot last without changing any user indices.
     */
    if (!kernel_.diagnostics_.empty() && diagnostic_buffer_.recording_) {
        kernel_.graph_.nodes_[diagnostic_buffer_.index_].data_ = kernel_.atomics_.size();
    }
    /*
     * Preserve analytic derivative rules until every Grad call has recorded
     * its expression. Only then expand portable math for all targets.
     */
    /*
     * Carry payload policy on the original instructions. Finite literals
     * and integer conversions require no checks. Keeping this out of the
     * scalar node stream avoids spills and repeated interpreter dispatch.
     */
    for (std::size_t pc = 0; pc < kernel_.graph_.nodes_.size(); ++pc) {
        auto& node = kernel_.graph_.nodes_[pc];
        if (node.op_ == Op::BLOCK_DIM) {
            node.op_   = Op::UINT;
            node.data_ = kernel_.BlockSize();
        }
        if (node.op_ == Op::CALL && node.type_ == "f64") {
            CheckDoubleCall(kernel_.Nodes(), pc);
        }
        if (PreservesPayload(node)) {
            for (std::size_t j = 0; j < 2; ++j) {
                const auto operand = kernel_.graph_.nodes_[node.inputs_[j]].op_;
                if (operand != Op::LITERAL && operand != Op::CAST &&
                    (!j || node.inputs_[0] != node.inputs_[1])) {
                    node.nan_inputs_ |= static_cast<std::uint8_t>(1u << j);
                }
            }
        }
    }
    if (std::ranges::any_of(kernel_.Nodes(), [](const Node& node) {
            return (node.op_ == Op::CALL && node.type_ == "f64") || node.op_ == Op::SIN ||
                   node.op_ == Op::COS || node.op_ == Op::CBRT || node.op_ == Op::SQRT ||
                   node.op_ == Op::TAN || node.op_ == Op::ATAN || node.op_ == Op::ATAN2 ||
                   node.op_ == Op::ACOS || node.op_ == Op::ASIN || node.op_ == Op::TANH ||
                   node.op_ == Op::ERF || node.op_ == Op::ERFC || node.op_ == Op::ERFINV ||
                   node.op_ == Op::ERFCINV || node.op_ == Op::MIN || node.op_ == Op::MAX ||
                   node.op_ == Op::POW || node.op_ == Op::COSH || node.op_ == Op::SINH ||
                   node.op_ == Op::LOG || node.op_ == Op::LOG2 || node.op_ == Op::LOG10 ||
                   node.op_ == Op::EXP;
        })) {
        kernel_ = Rewrite(kernel_, Pass::MATH, gradual_);
    }
    if (optimize) {
        Optimize(kernel_.graph_.nodes_);
    }
    return std::move(kernel_);
}

/**
 * @brief Check identity and lexical visibility before accessing a definition.
 * @param value Borrowed operand.
 * @return The definition until the next insertion.
 * @throws std::logic_error For a stale, unrelated or inaccessible node.
 */
const Node& Recording::Resolve(Value value) const {
    if (value.recording_ != token_ || value.index_ >= kernel_.graph_.nodes_.size()) {
        throw std::logic_error("Value belongs to another kernel");
    }

    /*
     * A definition must dominate the use. Sibling blocks can have equal depth
     * but never share the same opening instruction.
     */
    const auto& node  = kernel_.graph_.nodes_[value.index_];
    auto        owner = node.op_ == Op::LOOP ? value.index_ + 1 : node.block_;
    for (auto scope = block_; scope; scope = kernel_.graph_.nodes_[scope - 1].block_) {
        if (scope == owner) {
            return node;
        }
    }
    if (owner) {
        throw std::logic_error("Value escaped its defining region");
    }
    return node;
}

/**
 * @brief Reject divergent declarations without requiring physical lane exchange.
 * @throws std::logic_error Outside the uniform root region.
 */
void Recording::RequireUniform() const {
    if (block_) {
        throw std::logic_error("Tile operations require a uniform root region");
    }
}

/**
 * @brief Resolve the width used for local lane indexing.
 * @return Requested width, defaulting to the native tile width.
 */
std::uint32_t Recording::LaneWidth() noexcept {
    if (!kernel_.block_size_) {
        kernel_.block_size_ = kGroupSize;
    }
    return kernel_.block_size_;
}

/**
 * @brief Require all lanes to execute the same sequence of collectives.
 * @throws std::logic_error Outside the uniform root region or with an unsupported width.
 */
void Recording::RequireGroup() {
    RequireUniform();
    if (LaneWidth() != kGroupSize) {
        throw std::invalid_argument("Tile operations require 64 threads per block");
    }
    kernel_.collective_  = true;
    kernel_.group_words_ = std::max(kernel_.group_words_, kGroupSize);
}

/**
 * @brief Reserve permanent stack slots beyond two temporary lane arrays.
 * @param words Number of persistent words, zero for temporary use only.
 * @return Base word of this allocation.
 * @throws std::logic_error For divergent declarations or excess workgroup storage.
 */
std::uint32_t Recording::ReserveGroup(std::uint32_t words) {
    RequireUniform();
    constexpr std::uint32_t kMaxWords = 16 * 1024 / sizeof(std::uint32_t);
    const auto              start     = std::max(kernel_.group_words_, 2 * kGroupSize);
    if (words > kMaxWords - start) {
        throw std::logic_error("Tile storage exceeds 16 KiB per workgroup");
    }
    kernel_.group_words_ = start + words;
    return start;
}

/**
 * @brief Reserve a fixed range of words for each logical thread.
 * @param words Positive element count.
 * @return Zero-based offset within the private address space.
 * @throws std::logic_error When the total cannot be addressed with 32-bit indices.
 */
std::uint32_t Recording::ReservePrivate(std::uint32_t words) {
    const auto base = kernel_.scratch_words_;
    if (!words || words > UINT32_MAX - base) {
        throw std::invalid_argument("Private array exceeds the 32-bit word address space");
    }
    kernel_.scratch_words_ += words;
    return static_cast<std::uint32_t>(base);
}

/**
 * @brief Register the minimum extent needed by a typed view of a binding.
 * @param binding An input or a read-only table.
 * @param words Required element count, including all referenced mip levels.
 * @throws std::logic_error For invalid bindings or recording scopes.
 */
void Recording::RequireStorage(Value binding, std::uint32_t words) {
    const auto& source = Resolve(binding);
    if (source.op_ != Op::INPUT && source.op_ != Op::TABLE) {
        throw std::logic_error("Typed read requires an input or a table");
    }
    auto& limits    = source.op_ == Op::INPUT ? kernel_.required_inputs_ : kernel_.required_tables_;
    const auto slot = source.data_;
    if (limits.size() <= slot) {
        limits.resize(slot + 1);
    }
    limits[slot] = std::max(limits[slot], words);
}

/**
 * @brief Require the bound input to have a specific logical rank at launch.
 * @param input Read-only float binding from the current program.
 * @param rank Expected number of axes from one through four.
 * @throws std::logic_error For an invalid binding, rank or conflicting requirement.
 */
void Recording::RequireRank(Value input, std::uint8_t rank) {
    const auto& source = Resolve(input);
    if (source.op_ != Op::INPUT || rank == 0 || rank > 4) {
        throw std::invalid_argument("Expected a rank-constrained input binding");
    }

    /*
     * Multiple operations can constrain the same binding. Keep one
     * check per slot, independent of how many queries the kernel makes.
     */
    auto&      ranks = kernel_.required_ranks_;
    const auto slot  = source.data_;
    if (ranks.size() <= slot) {
        ranks.resize(slot + 1);
    }
    if (ranks[slot] != 0 && ranks[slot] != rank) {
        throw std::invalid_argument("Conflicting input ranks");
    }
    ranks[slot] = rank;
}

/**
 * @brief Pair a read-only field with an atomic word per logical input element.
 * @param input External scalar data binding.
 * @param adjoint Atomic buffer accumulating FP32 derivatives.
 * @throws std::logic_error For invalid storage kinds or recording scopes.
 */
void Recording::RequireAdjoint(Value input, Value adjoint) {
    const auto& source = Resolve(input);
    const auto& target = Resolve(adjoint);
    if (source.op_ != Op::INPUT || target.op_ != Op::ATOMIC_BUFFER) {
        throw std::logic_error("Expected a read-only input and atomic derivative buffer");
    }
    kernel_.adjoint_slots_.emplace_back(source.data_, target.data_);
}

/**
 * @brief Reserve a contiguous record in the device log at execution time.
 * @param site Parsed format with one or two payload words per field.
 * @param words Unsigned payload words in argument order.
 * @throws std::logic_error For invalid operands or an oversized record.
 */
void Recording::Message(Diagnostic site, std::span<const Value> words) {
    /*
     * One reservation keeps an entire shaped diagnostic contiguous. The
     * printf argument limit is separate from the internal log capacity.
     */
    const auto extra = std::ranges::count_if(site.fields_, &DiagnosticField::wide_);
    if (words.size() != site.fields_.size() + extra || words.size() > kDiagnosticWords - 3 ||
        site.text_.size() != site.fields_.size() + 1) {
        throw std::invalid_argument("Invalid diagnostic record");
    }
    site.words_ = static_cast<std::uint32_t>(words.size());
    for (auto word : words) {
        if (Resolve(word).type_ != "u32") {
            throw std::invalid_argument("Diagnostics require packed words");
        }
    }
    /*
     * IDs remain unique across task graphs sharing one device log.
     * The first site can be inside a branch, but its binding is global.
     */
    static std::atomic<std::uint64_t> next{1};
    const auto                        id = next.fetch_add(1, std::memory_order_relaxed);
    if (id > UINT32_MAX) {
        throw std::length_error("Diagnostic site IDs exhausted");
    }
    if (kernel_.diagnostics_.empty()) {
        diagnostic_buffer_ = Append(Op::ATOMIC_BUFFER, "atomic<u32>", {}, SIZE_MAX);
        kernel_.graph_.nodes_.back().block_ = 0;
    }
    site.id_ = static_cast<std::uint32_t>(id);
    kernel_.diagnostics_.push_back(std::move(site));
    /*
     * The first two words hold the reservation count and a sticky
     * overflow bit. Never write part of a record past the boundary.
     */
    const auto size   = static_cast<std::uint32_t>(words.size() + 1);
    const auto update = [&](AtomicOp op, Value offset, Value payload) {
        return Append(
            Op::ATOMIC,
            "u32",
            std::array{diagnostic_buffer_, offset, payload},
            static_cast<std::size_t>(op));
    };
    const auto begin = update(AtomicOp::ADD, UInt(0), UInt(size));
    const auto limit = UInt(kDiagnosticWords - 1 - size);
    If(begin < limit, [&] {
        (void)update(AtomicOp::EXCHANGE, begin + UInt(2), UInt(static_cast<std::uint32_t>(id)));
        for (unsigned i = 0; i < words.size(); ++i) {
            (void)update(AtomicOp::EXCHANGE, begin + UInt(3 + i), words[i]);
        }
    });
    If(limit <= begin, [&] { (void)update(AtomicOp::EXCHANGE, UInt(1), UInt(1)); });
}

/**
 * @brief Retain the last message for replay and reverse output on a tape.
 * @param operand Floating value, empty for text, discrete values and temporary triples.
 * @throws std::logic_error For unsupported control flow or operand types.
 */
void Recording::Printed(Value operand) {
    if (!watch_prints_) {
        return;
    }
    /*
     * A top-level predicate remains live during the reverse pass. Nested
     * predicates and loops require per-iteration saved control state.
     */
    Value guard{};
    if (block_) {
        const auto& region = kernel_.graph_.nodes_[block_ - 1];
        if (region.op_ != Op::IF || region.block_) {
            throw std::logic_error("Tape print requires a top-level message or one If");
        }
        guard = Value{token_, region.inputs_.front()};

        /*
         * Linear thread IDs are unique. XOR with a constant permutes
         * them, so either form admits at most k lanes below k. Keep
         * the full domain for dynamic bounds and repeated coordinates.
         * The reverse message inherits this metadata and the same guard.
         */
        const auto& test = Resolve(guard);
        if (test.op_ == Op::LT || test.op_ == Op::LE) {
            const auto& left     = kernel_.graph_.nodes_[test.inputs_[0]];
            const auto& limit    = kernel_.graph_.nodes_[test.inputs_[1]];
            const bool  permuted = left.op_ == Op::BIT_XOR &&
                                   kernel_.graph_.nodes_[left.inputs_[0]].op_ == Op::TID &&
                                   kernel_.graph_.nodes_[left.inputs_[1]].op_ == Op::UINT;
            if ((left.op_ == Op::TID || permuted) && limit.op_ == Op::UINT &&
                limit.data_ < UINT32_MAX) {
                kernel_.diagnostics_.back().max_lanes_ =
                    static_cast<std::uint32_t>(limit.data_) + (test.op_ == Op::LE);
            }
        }
    }
    if (operand.recording_ && IsLinear(operand)) {
        throw std::logic_error("Tape print requires scalar components or a temporary Vector3");
    }
    /*
     * Resolve half and double projections while their lexical region
     * is still active. A branch-local temporary may be dead at replay.
     */
    prints_.push_back(
        {kernel_.graph_.nodes_.size(), guard, operand.recording_ ? Anchor(operand) : SIZE_MAX});
}

/**
 * @brief Append an ordered instruction after validating its edges.
 * @param op Primitive operation.
 * @param type Owned result type key.
 * @param args Operands in evaluation order.
 * @param data Opcode-specific payload.
 * @return A handle to the inserted instruction.
 * @throws std::logic_error For inaccessible operands.
 */
Value Recording::Append(
    Op                     op,
    std::string_view       type,
    std::span<const Value> args,
    std::size_t            data) {
    /*
     * Resolve all edges while node storage is stable.
     */
    if (op == Op::EXCHANGE || op == Op::GROUP_BARRIER) {
        RequireGroup();
    }
    if (op == Op::GROUP_STORE || op == Op::GROUP_LOAD) {
        /*
         * Stores may run inside a masked branch. The subsequent
         * publication barrier still requires uniform participation.
         */
        if (LaneWidth() != kGroupSize) {
            throw std::invalid_argument("Tile storage requires 64 threads per block");
        }
        kernel_.collective_ = true;
    }
    Node node{op, std::string(type), {}, data, block_};
    for (auto arg : args) {
        (void)Resolve(arg);
        node.inputs_.push_back(arg.index_);
    }
    kernel_.graph_.nodes_.push_back(std::move(node));
    has_effect_ |= op == Op::STORE || op == Op::BREAKPOINT ||
                   (op == Op::ATOMIC && (!diagnostic_buffer_.recording_ ||
                                         args.front().index_ != diagnostic_buffer_.index_));
    return {token_, kernel_.graph_.nodes_.size() - 1};
}

/**
 * @brief Reserve one unique binding at the root.
 * @param op Input, buffer or parameter.
 * @param name Name copied into the binding table.
 * @param type Type key for opaque resources, empty for scalar bindings.
 * @param atomicCount Number of words for atomic storage, zero otherwise.
 * @return A typed handle to the slot.
 * @throws std::logic_error For duplicate names or nested declarations.
 */
Value Recording::Bind(
    Op               op,
    std::string_view name,
    std::string_view type,
    std::uint32_t    atomicCount) {
    if (block_ || name.empty() ||
        std::ranges::find(kernel_.atomics_, name) != kernel_.atomics_.end() ||
        std::ranges::find(kernel_.tables_, name) != kernel_.tables_.end() ||
        std::ranges::find(kernel_.resources_, name) != kernel_.resources_.end() ||
        std::ranges::find(kernel_.buffers_, name) != kernel_.buffers_.end() ||
        std::ranges::find(kernel_.parameters_, name) != kernel_.parameters_.end()) {
        throw std::logic_error("Bindings must be unique nonempty names at kernel scope");
    }

    /*
     * Buffer and scalar arguments have independent compact slot spaces.
     */
    if (op == Op::ATOMIC_BUFFER) {
        kernel_.atomics_.emplace_back(name);
        kernel_.atomic_lengths_.push_back(atomicCount);
        return Append(op, "atomic<u32>", {}, kernel_.atomics_.size() - 1);
    }
    if (op == Op::TABLE) {
        kernel_.tables_.emplace_back(name);
        return Append(op, "table<u32>", {}, kernel_.tables_.size() - 1);
    }
    if (op == Op::RESOURCE) {
        kernel_.resources_.emplace_back(name);
        return Append(op, type, {}, kernel_.resources_.size() - 1);
    }
    auto& slots = op == Op::PARAM ? kernel_.parameters_ : kernel_.buffers_;
    slots.emplace_back(name);
    return Append(
        op,
        op == Op::PARAM ? "f32" : (op == Op::INPUT ? "input<f32>" : "buffer<f32>"),
        {},
        slots.size() - 1);
}

/**
 * @brief Enter a structured conditional or loop for either frontend.
 * @param op IF, LOOP or WHILE.
 * @param args Exactly one boolean for IF and no operands for loops.
 * @return Opening instruction, usable as the induction variable for LOOP.
 * @throws std::logic_error For an invalid opener or predicate.
 */
Value Recording::BeginRegion(Op op, std::span<const Value> args) {
    if (op == Op::IF) {
        if (args.size() != 1 || Resolve(args.front()).type_ != "bool") {
            throw std::logic_error("If requires a boolean condition");
        }
    } else if ((op != Op::LOOP && op != Op::WHILE) || !args.empty()) {
        throw std::logic_error("Invalid loop opener");
    }
    const auto begin = Append(op, op == Op::LOOP ? "u32" : "void", args, 0);
    block_           = begin.index_ + 1;
    return begin;
}

/**
 * @brief Link one loop predicate to its immediately enclosing WHILE.
 * @param condition Boolean recomputed before each iteration.
 * @throws std::logic_error For an invalid or duplicate predicate.
 */
void Recording::TestRegion(Value condition) {
    if (!block_ || kernel_.graph_.nodes_[block_ - 1].op_ != Op::WHILE ||
        kernel_.graph_.nodes_[block_ - 1].data_) {
        throw std::logic_error("Expected a while loop without a test");
    }
    if (Resolve(condition).type_ != "bool") {
        throw std::logic_error("While requires a boolean condition");
    }
    /*
     * A test always follows its opener, so its index cannot be zero.
     * Replace this temporary marker with the exit when closing the loop.
     */
    const auto test                         = Append(Op::TEST, "void", {&condition, 1}, block_ - 1);
    kernel_.graph_.nodes_[block_ - 1].data_ = test.index_;
}

/**
 * @brief Close the innermost region and link both ends.
 * @throws std::logic_error For an unmatched end or a missing while test.
 */
void Recording::EndRegion() {
    if (!block_) {
        throw std::logic_error("Unexpected region end");
    }
    const auto begin = block_ - 1;
    if (kernel_.graph_.nodes_[begin].op_ == Op::WHILE && !kernel_.graph_.nodes_[begin].data_) {
        throw std::logic_error("Missing while test");
    }
    const auto end                     = Append(Op::END, "void", {}, begin);
    kernel_.graph_.nodes_[begin].data_ = end.index_;
    block_                             = kernel_.graph_.nodes_[begin].block_;
}

/**
 * @brief Link a block opener and terminator for interpreters and generators.
 * @param op Conditional or loop opcode.
 * @param args Predicate for conditionals only.
 * @param body Called once with the opening instruction.
 * @throws std::logic_error For a non-boolean guard.
 */
void Recording::Region(Op op, std::span<const Value> args, const std::function<void(Value)>& body) {
    const auto begin = BeginRegion(op, args);
    body(begin);
    if (block_ != begin.index_ + 1) {
        throw std::logic_error("Unclosed child region");
    }
    EndRegion();
}

/**
 * @brief Record one checked call with independent projections.
 * @param operation Borrowed concrete contract.
 * @param arguments Ordered input handles.
 * @return Handles to typed results.
 * @throws std::logic_error For invalid types or arity.
 */
std::vector<Value> Recording::Invoke(const Operator& operation, std::span<const Value> arguments) {
    if (operation.name_.empty() || operation.inputs_.size() != arguments.size()) {
        throw std::logic_error("Invalid extension name or arity");
    }

    /*
     * Validate the entire call before publishing the first result.
     */
    for (std::size_t i = 0; i < arguments.size(); ++i) {
        if (Resolve(arguments[i]).type_ != operation.inputs_[i]) {
            throw std::logic_error(operation.name_ + ": argument type mismatch");
        }
    }
    for (const auto& type : operation.outputs_) {
        if (type.empty() || type == "void") {
            throw std::logic_error("Invalid projection type");
        }
    }
    if (block_ && operation.scope_ != Scope::THREAD) {
        throw std::logic_error("Collective requires a uniform root region");
    }

    /*
     * A single call owns all results, even for an effectful operation.
     */
    kernel_.extensions_.push_back(operation);
    has_effect_ |= operation.effect_ != Effect::PURE && operation.effect_ != Effect::READ;
    const auto         call = Append(Op::CALL, "void", arguments, kernel_.extensions_.size() - 1);
    std::vector<Value> results;
    for (const auto& type : operation.outputs_) {
        results.push_back(Append(Op::RESULT, type, {&call, 1}, results.size()));
    }
    return results;
}

/**
 * @brief Preserve a floating operation before integer encoding hides its derivatives.
 * @param op Logical floating-point opcode.
 * @param args Original operands, copied during recording.
 * @param result Fresh narrow scalar or widened binary32 result.
 * @return The same result handle.
 * @throws std::logic_error For a duplicate instruction or invalid input count.
 */
Value Recording::TrackFloat16(Op op, std::initializer_list<Value> args, Value result) {
    /*
     * Every operation has one fresh storage instruction. Keeping the entries
     * ordered lets a reverse sweep advance one cursor without a hash table.
     */
    Float16Adjoint entry{Anchor(result), op, {}, result};
    if (args.size() > entry.args_.size() || args.size() == 0 ||
        (!narrow_.empty() && narrow_.back().index_ >= entry.index_)) {
        throw std::logic_error("Invalid narrow derivative entry");
    }
    std::ranges::copy(args, entry.args_.begin());
    narrow_.push_back(entry);
    return result;
}

/**
 * @brief Register the joint derivative for a private group of scalar output instructions.
 * @param input Source scalar, vector or matrix.
 * @param output Scalar or newly computed aggregate in component order.
 * @param pullback Recording-time closure mapping an output seed to the input shape.
 * @return Result handle with grouped components. The callback never enters a frozen kernel.
 * @throws std::logic_error For invalid, overlapping or non-consecutive results.
 */
Value Recording::WithPullback(Value input, Value output, std::function<Value(Value)>&& pullback) {
    if (!pullback) {
        throw std::invalid_argument("Missing derivative function");
    }
    return WithPullbacks({&input, 1}, output, [fn = std::move(pullback)](Value seed) {
        return std::vector<Value>{fn(seed)};
    });
}

/**
 * @brief Associate a joint derivative with scalar or shaped operands.
 * @param inputs Source handles, copied before returning.
 * @param output Scalar or consecutive components in definition order.
 * @param pullback Closure returning one matching derivative for each input.
 * @return Output with consecutive component storage.
 * @throws std::logic_error For invalid operands or non-consecutive outputs.
 */
Value Recording::WithPullbacks(
    std::span<const Value>                     inputs,
    Value                                      output,
    std::function<std::vector<Value>(Value)>&& pullback) {
    /*
     * Only a fresh, contiguous run of final results may be replaced in
     * the reverse sweep. No consumer can observe unfinished sibling results.
     */
    auto       result = IsLinear(output) ? ReadLinear(output) : LinearRef{};
    const bool wide   = result && IsFloat64(result->elements_.front());
    if (wide || (result && IsBinary16(result->elements_.front()))) {
        /*
         * Each packed computation lowers to multiple instructions. Give the
         * group a contiguous row of final payloads, independent of the
         * number and ordering of the intermediate conversion steps.
         */
        const auto         mask = UInt(wide ? 0 : 65535);
        std::vector<Value> packed;
        packed.reserve(result->elements_.size());
        for (auto x : result->elements_) {
            packed.push_back(wide ? CopyDouble(x, mask) : CopyHalf(x, mask));
        }
        output = PackLinear(result->rows_, result->columns_, std::move(packed), result->kind_);
        result = ReadLinear(output);
    } else if (
        !result && IsFloat64(output) && !pullbacks_.empty() &&
        Anchor(output) == pullbacks_.back().last_) {
        /*
         * An analytic rule such as length or determinant replaces the last
         * scalar operation without altering derivatives of its other users.
         */
        output = CopyDouble(output, UInt(0));
    }
    const auto first = Anchor(result ? result->elements_.front() : output);
    const auto last  = Anchor(result ? result->elements_.back() : output);
    if (inputs.empty() || !pullback || (!pullbacks_.empty() && first <= pullbacks_.back().last_)) {
        throw std::logic_error("Invalid input or overlapping derivative groups");
    }
    for (auto input : inputs) {
        const auto components = IsLinear(input)
                                    ? std::span<const Value>(ReadLinear(input)->elements_)
                                    : std::span<const Value>(&input, 1);
        if (std::ranges::any_of(components, [first](Value x) { return Anchor(x) >= first; })) {
            throw std::logic_error("Derivative inputs must precede the result");
        }
    }
    for (std::size_t i = 0; result && i < result->elements_.size(); ++i) {
        if (Anchor(result->elements_[i]) != first + i) {
            throw std::logic_error("Expected consecutive linear results");
        }
    }
    pullbacks_.push_back({
        first, last, {inputs.begin(), inputs.end()},
          output, std::move(pullback)
    });
    return output;
}

/**
 * @brief Accumulate a vector-Jacobian product in one reverse traversal of the scalar IR.
 * @param outputs Homogeneous numeric components from the current recording.
 * @param inputs Flattened differentiation targets, including explicit read snapshots.
 * @param seeds One matching numeric weight per output, or empty for a single unit-weight result.
 * @return Ordered derivatives in target precision, with zero for integer array inputs.
 * @throws std::logic_error For invalid operands, seed counts or unsupported effects.
 */
std::vector<Value> Recording::Gradient(
    std::span<const Value> outputs,
    std::span<const Value> inputs,
    std::span<const Value> seeds) {
    if ((inputs.empty() && seeds.empty()) || outputs.empty() ||
        (seeds.empty() ? outputs.size() != 1 : outputs.size() != seeds.size())) {
        throw std::invalid_argument("Gradient input, output or seed count mismatch");
    }

    /*
     * Reject invalid handles before using any of their indices as bounds.
     * A seed weights the output and is not itself differentiated in this pass.
     */
    const bool discrete = IsInteger(outputs.front());
    for (auto group : {outputs, inputs, seeds}) {
        for (auto value : group) {
            if (IsInteger(value)) {
                (void)IntegerTypeOf(value);
            } else if (IsFloat64(value)) {
                (void)Bits64(value);
            } else if (IsFloat16(value)) {
                (void)Bits16(value);
            } else if (Resolve(value).type_ != "f32") {
                throw std::invalid_argument("Gradient operands must be numeric snapshots");
            }
        }
    }
    for (auto value : outputs) {
        if (IsInteger(value) != discrete) {
            throw std::invalid_argument("Mixed integer and floating gradient outputs");
        }
    }
    for (std::size_t i = 0; i < seeds.size(); ++i) {
        if (discrete != IsInteger(seeds[i]) ||
            (discrete && IntegerTypeOf(outputs[i]) != IntegerTypeOf(seeds[i]))) {
            throw std::invalid_argument("Mismatched integer gradient seed");
        }
        if (IsFloat64(outputs[i]) != IsFloat64(seeds[i])) {
            throw std::invalid_argument("Mismatched binary64 gradient seed");
        }
        if (IsFloat16(outputs[i]) || IsFloat16(seeds[i])) {
            CheckFloat16(outputs[i], seeds[i]);
        }
    }

    /*
     * A seeded floating pullback can have an empty domain, for example
     * a type-only constructor. Validate all handles and seed types first.
     * Never compute the minimum anchor of an empty input span.
     */
    if (inputs.empty()) {
        if (discrete) {
            throw std::invalid_argument("Expected floating output for a targetless pullback");
        }
        return {};
    }

    /*
     * Warp skips integer scalar and vector accumulation into input arrays.
     * Only floating components get reverse slots. Raw storage words may
     * alias narrow or double payloads and cannot identify derivatives.
     * A numeric conversion to an integer also stops the floating path.
     */
    if (discrete || std::ranges::any_of(inputs, IsInteger)) {
        std::vector<Value> values(inputs.size());
        std::vector<Value> active;
        for (std::size_t i = 0; i < inputs.size(); ++i) {
            const auto input = inputs[i];
            if (IsInteger(input)) {
                values[i] = IntegerLike(input, 0);
            } else if (discrete) {
                values[i] = FloatLike(input, 0);
            } else {
                active.push_back(input);
            }
        }

        /*
         * Preserve duplicates and the original order without visiting the
         * arithmetic graph once per target. The filtered call is floating only.
         */
        if (!active.empty()) {
            const auto slopes = Gradient(outputs, active, seeds);
            auto       next   = slopes.begin();
            for (auto& value : values) {
                if (!value.recording_) {
                    value = *next++;
                }
            }
        }
        return values;
    }
    const auto first   = Anchor(std::ranges::min(inputs, {}, Anchor));
    const auto last    = Anchor(std::ranges::max(outputs, {}, Anchor));
    const auto zero    = Constant(0);
    const auto zeroFor = [&](Value x) {
        return (IsFloat16(x) || IsFloat64(x)) ? FloatLike(x, 0) : zero;
    };

    /*
     * Visit the union of all output slices. Repeated handles in a result
     * receive the sum of their seeds before propagating through their uses.
     */
    const auto active = kernel_.group_words_ ? std::optional{Tid() < Count()} : std::nullopt;
    std::vector<std::optional<Value>> adjoints(first <= last ? last - first + 1 : 0);
    for (std::size_t i = 0; i < outputs.size(); ++i) {
        const auto index = Anchor(outputs[i]);
        if (index >= first) {
            auto& slot   = adjoints[index - first];
            auto  weight = seeds.empty() ? FloatLike(outputs[i], 1) : seeds[i];

            /*
             * Tail lanes participate in each exchange, but have no output
             * contribution. Mask at the root only: intermediate transposes
             * can route live cotangents through those same lanes.
             */
            if (active) {
                weight = Select(*active, weight, zeroFor(weight));
            }
            slot = slot ? *slot + weight : weight;
        }
    }

    /*
     * One slot per graph identity accumulates repeated arguments both
     * within a shaped input and across unrelated scalar expressions.
     */
    const auto accumulate = [&](std::size_t source, Value contribution) {
        if (source >= first) {
            auto& slot = adjoints[source - first];
            slot       = slot ? *slot + contribution : contribution;
        }
    };

    /*
     * Preserve ordinary operators for higher derivatives. Defer the
     * bit-level restoration of tiny polar slopes until the math pass.
     */
    const auto start   = gradual_.size();
    const auto gradual = [&](Value value) {
        if (kernel_.Math() == MathMode::PORTABLE) {
            gradual_.push_back(value.index_);
        }
        return value;
    };
    /*
     * Visit messages between the same two operations as in the primal.
     * Reading all cotangents after the sweep would incorrectly include
     * uses of the value that preceded the print. Copy metadata before
     * Message grows the kernel's diagnostic table.
     */
    auto pending    = replay_prints_ ? prints_.size() : 0;
    replay_prints_  = false;
    const auto emit = [&](std::size_t before) {
        while (pending && prints_[pending - 1].position_ > before) {
            const auto print = prints_[--pending];
            auto       site  = kernel_.diagnostics_[pending];
            site.text_.front().insert(0, "adj: ");
            std::vector<Value> words;
            const auto         index = print.operand_;
            if (index >= first && index <= last && adjoints[index - first]) {
                const auto slope = *adjoints[index - first];
                if (IsFloat64(slope)) {
                    const auto bits = Bits64(slope);
                    words.assign(bits.begin(), bits.end());
                } else {
                    words.push_back(AsUInt(IsFloat16(slope) ? Float(slope) : slope));
                }
            } else {
                /*
                 * Literals retain their text. A freshly constructed triple
                 * has no subsequent uses, so its own adjoint is zero.
                 */
                if (site.words_) {
                    words.resize(site.words_, UInt(0));
                }
                if (site.fields_.size() == 3) {
                    site.text_.back() = "\n";
                }
            }
            if (print.guard_.recording_) {
                If(print.guard_, [&] { Message(std::move(site), words); });
            } else {
                Message(std::move(site), words);
            }
        }
    };
    auto group = pullbacks_.size(), narrow = narrow_.size();
    for (auto i = last; i > first; --i) {
        if (pending) {
            emit(i);
        }
        if (!adjoints[i - first]) {
            continue;
        }

        /*
         * A consumer of any component was recorded after the whole group.
         * At its highest active output, all sibling seeds are therefore
         * final. Seed missing components with zero, then skip the siblings.
         */
        while (group && pullbacks_[group - 1].first_ > i) {
            --group;
        }
        if (group && i <= pullbacks_[group - 1].last_) {
            const auto rule = pullbacks_[--group];
            if (rule.first_ <= first) {
                break;
            }
            auto seed = *adjoints[i - first];
            if (IsLinear(rule.output_)) {
                const auto         output = ReadLinear(rule.output_);
                const auto         fill   = zeroFor(output->elements_.front());
                std::vector<Value> weights(output->elements_.size(), fill);
                for (auto index = rule.first_; index <= i; ++index) {
                    weights[index - rule.first_] = adjoints[index - first].value_or(fill);
                }
                seed =
                    PackLinear(output->rows_, output->columns_, std::move(weights), output->kind_);
            }
            const auto slopes = rule.evaluate_(seed);
            if (slopes.size() != rule.inputs_.size()) {
                throw std::logic_error("Linear derivative returned the wrong input count");
            }
            for (std::size_t target = 0; target < slopes.size(); ++target) {
                if (!IsLinear(rule.inputs_[target])) {
                    accumulate(Anchor(rule.inputs_[target]), slopes[target]);
                    continue;
                }
                const auto input = ReadLinear(rule.inputs_[target]);
                const auto slope = ReadLinear(slopes[target]);
                if (slope->rows_ != input->rows_ || slope->columns_ != input->columns_ ||
                    slope->kind_ != input->kind_) {
                    throw std::logic_error("Linear derivative returned the wrong shape");
                }
                for (std::size_t j = 0; j < slope->elements_.size(); ++j) {
                    accumulate(Anchor(input->elements_[j]), slope->elements_[j]);
                }
            }
            i = rule.first_;
            continue;
        }

        /*
         * Copy the semantic rule before its evaluation can extend the tape.
         * Raw payload constructors end the traversal. A read from a mutable
         * local still needs an explicit target to avoid replaying mutation.
         */
        const auto g = *adjoints[i - first];
        while (narrow && narrow_[narrow - 1].index_ > i) {
            --narrow;
        }
        if (narrow && narrow_[narrow - 1].index_ == i) {
            const auto rule     = narrow_[--narrow];
            const auto partials = rule.Evaluate(g);
            for (std::size_t j = 0; j < partials.size(); ++j) {
                if (partials[j].recording_) {
                    accumulate(Anchor(rule.args_[j]), partials[j]);
                }
            }
            continue;
        }
        if (IsFloat16(g) || IsFloat64(g)) {
            if (kernel_.graph_.nodes_[i].op_ == Op::GET &&
                std::ranges::none_of(inputs, [i](Value input) { return Anchor(input) == i; })) {
                throw std::logic_error("Grad cannot replay mutable floating reads");
            }
            continue;
        }

        /*
         * Copy operand IDs before appending any new instruction. The backing
         * node vector may reallocate during each emitted expression.
         */
        const Value y{token_, i};
        const auto  op   = Resolve(y).op_;
        const auto  args = Resolve(y).inputs_;
        const auto  arg  = [&](std::size_t j) { return Value{token_, args.at(j)}; };
        const auto  add  = [&](std::size_t j, Value contribution) {
            accumulate(args.at(j), contribution);
        };

        /*
         * A requested snapshot is a leaf even when another target has
         * an earlier ID. Unrequested mutable reads remain unsupported.
         */
        if (((op == Op::LOAD && kernel_.graph_.nodes_[args.front()].op_ == Op::BUFFER) ||
             op == Op::AS_FLOAT || op == Op::GET) &&
            std::ranges::any_of(inputs, [i](Value input) { return input.index_ == i; })) {
            continue;
        }
        switch (op) {
        case Op::ADD:
            add(0, g);
            add(1, g);
            break;
        case Op::SUB:
            /*
             * Warp subtracts from an initially zero cotangent. Flipping
             * the sign bit instead changes signed zeros and NaNs, including
             * the singular quaternion derivative at the origin.
             */
            add(0, g);
            add(1, zero - g);
            break;
        case Op::NEG: add(0, Detail::NativeNegate(g)); break;
        case Op::MUL:
            add(0, g * arg(1));
            add(1, g * arg(0));
            break;
        case Op::FMA:
            add(0, g * arg(1));
            add(1, g * arg(0));
            add(2, g);
            break;
        case Op::DIV:
            add(0, g / arg(1));
            add(1, Detail::NativeNegate(g) * y / arg(1));
            break;
        case Op::SIN: add(0, g * Cos(arg(0))); break;
        case Op::COS: add(0, Detail::NativeNegate(g) * Sin(arg(0))); break;
        case Op::TAN: {
            /*
             * Evaluate the reciprocal of the squared cosine first.
             * Only zero contributes nothing in unchecked Warp builds.
             * NaNs enter the arithmetic because they compare unequal to zero.
             */
            const auto cosine = Cos(arg(0));
            const auto valid  = UInt(0) < (AsUInt(cosine) & UInt(0x7fffffffu));
            const auto square = Select(valid, cosine * cosine, Constant(1));
            add(0, Select(valid, (1.0f / square) * g, zero));
            break;
        }
        case Op::EXP: add(0, g * y); break;
        /*
         * Warp rounds the reciprocal before multiplying the scale and
         * cotangent. At signed zero the square root slope is infinite.
         */
        case Op::LOG:  add(0, (1.0f / arg(0)) * g); break;
        case Op::LOG2: add(0, (1.0f / arg(0)) * (1.0f / std::numbers::ln2_v<float>)*g); break;
        case Op::SQRT: add(0, 0.5f * (1.0f / y) * g); break;
        case Op::ABS:  add(0, Select(arg(0) < 0.0f, Detail::NativeNegate(g), g)); break;
        case Op::ASIN:
        case Op::ACOS: {
            /*
             * The unchecked adjoint skips a nonpositive or unordered
             * radicand. Round the reciprocal before applying the seed.
             */
            const auto radicand = 1.0f - arg(0) * arg(0);
            const auto valid    = zero < radicand;
            const auto partial  = (1.0f / Sqrt(Select(valid, radicand, Constant(1)))) * g;
            add(0, Select(valid, op == Op::ASIN ? partial : Detail::NativeNegate(partial), zero));
            break;
        }
        case Op::ATAN:  add(0, gradual(g / (1.0f + arg(0) * arg(0)))); break;
        case Op::ATAN2: {
            /*
             * At the origin the polar derivative contributes zero. For
             * an infinite numerator and denominator use the reference
             * quiet NaN explicitly, including on devices that negate it.
             */
            const auto x2        = gradual(arg(1) * arg(1));
            const auto y2        = gradual(arg(0) * arg(0));
            const auto radius    = gradual(x2 + y2);
            const auto valid     = gradual(zero < radius);
            const auto divisor   = Select(valid, radius, Constant(1));
            const auto undefined = AsFloat(UInt(0x7fc00000u));
            const auto partial   = [&](Value component, bool negate) {
                const auto slope = gradual(gradual(component / divisor) * g);
                return Select(
                    valid,
                    Select(
                        IsInf(component), undefined, negate ? Detail::NativeNegate(slope) : slope),
                    zero);
            };
            add(0, partial(arg(1), false));
            add(1, partial(arg(0), true));
            break;
        }
        case Op::SINH:    add(0, g * Cosh(arg(0))); break;
        case Op::COSH:    add(0, g * Sinh(arg(0))); break;
        case Op::TANH:    add(0, g * (1.0f - y * y)); break;
        case Op::ERF:
        case Op::ERFC:
        case Op::ERFINV:
        case Op::ERFCINV: {
            const bool inverse = op == Op::ERFINV || op == Op::ERFCINV;
            const auto sign    = op == Op::ERFC || op == Op::ERFCINV ? -1.0f : 1.0f;
            /*
             * The inverse derivative uses a positive exponent. Dividing
             * by a rounded density changes both overflow and rounding.
             */
            const auto partial = inverse ? 0.88622692545275801364f * Exp(y * y)
                                         : (2.0f * std::numbers::inv_sqrtpi_v<float>)*Exp(
                                               Detail::NativeNegate(arg(0)) * arg(0));
            /*
             * Subtracting a contribution from the adjoint keeps a NaN's
             * sign. Flipping the sign bit after the product would not.
             */
            add(0, sign < 0 ? zero - partial * g : partial * g);
            break;
        }
        case Op::CBRT: add(0, (1.0f / 3.0f) * (1.0f / (y * y)) * g); break;
        case Op::POW:
            add(0, arg(1) * Pow(arg(0), arg(1) - 1.0f) * g);
            add(1, Log(arg(0)) * y * g);
            break;
        case Op::MIN:
        case Op::MAX: {
            /*
             * Warp routes ties to the right operand and skips a single
             * NaN. The unary vector reductions have a separate first tie rule.
             */
            const auto a = OrderKey(AsUInt(arg(0))), b = OrderKey(AsUInt(arg(1)));
            const auto less = op == Op::MIN ? a < b : b < a;
            const auto no = UInt(0), yes = UInt(1);
            const auto left =
                no < Select(IsNan(arg(0)), no, Select(IsNan(arg(1)), yes, Select(less, yes, no)));
            add(0, Select(left, g, zero));
            add(1, Select(left, zero, g));
            break;
        }
        case Op::SELECT:
            add(1, Select(arg(0), g, zero));
            add(2, Select(arg(0), zero, g));
            break;
        case Op::LOAD:
            if (kernel_.graph_.nodes_[args.front()].op_ == Op::BUFFER) {
                throw std::logic_error("Grad cannot replay mutable array reads");
            }
            break;
        case Op::AS_FLOAT:
            if (kernel_.graph_.nodes_[args.front()].op_ == Op::EXCHANGE ||
                kernel_.graph_.nodes_[args.front()].op_ == Op::GROUP_LOAD ||
                kernel_.graph_.nodes_[args.front()].op_ == Op::RELOAD) {
                throw std::logic_error("Grad cannot replay mutable array or tile reads");
            }
            break;
        case Op::CAST:
        case Op::PARAM:
        case Op::LITERAL:
        case Op::CEIL:
        case Op::FLOOR:
        case Op::TRUNC:   break;
        default:
            throw std::logic_error("Grad needs a pure expression with a registered derivative");
        }
    }
    emit(0);
    /*
     * Preserve duplicate requests and supply zeros for disconnected inputs,
     * including targets recorded after every output.
     */
    std::vector<Value> gradients;
    gradients.reserve(inputs.size());
    for (auto input : inputs) {
        /*
         * A Warp adjoint array starts at positive zero. The final store
         * accumulates into that initial value even for a single -0 term.
         */
        const auto index   = Anchor(input);
        const auto initial = zeroFor(input);
        if (index > last || !adjoints[index - first]) {
            gradients.push_back(initial);
            continue;
        }
        const auto sum   = initial + *adjoints[index - first];
        const auto polar = gradual_.size() > start && !IsFloat16(input) && !IsFloat64(input);
        gradients.push_back(polar ? gradual(sum) : sum);
    }
    return gradients;
}

/**
 * @brief Preserve the exact bits of a finite literal.
 * @param value Scalar source.
 * @return A constant node.
 * @throws std::logic_error For nonfinite input or no recording.
 */
Value Literal(float value) {
    if (!std::isfinite(value)) {
        throw std::logic_error("Nonfinite literal");
    }
    return Recording::Current().Append(Op::LITERAL, "f32", {}, std::bit_cast<std::uint32_t>(value));
}

namespace {

/**
 * @brief Convert a checked flat logical index into a physical address using runtime strides.
 * @param array Float binding.
 * @param index In-range flat index or zero for an empty input.
 * @return Element offset from the start of the bound interval.
 * @throws std::logic_error For an invalid recording.
 */
Value Address(Value array, Value index) {
    /*
     * Dense launches skip all coordinate divisions. The same frozen graph can
     * later receive a transposed, reversed or broadcast view on any device.
     */
    const auto field = [&](std::uint32_t offset) {
        return Recording::Current().Append(Op::ARRAY_FIELD, "u32", {&array, 1}, offset);
    };
    const auto address = Local(index);
    If(UInt(0) < field(kViewStrided), [&] {
        /*
         * Padded singleton axes contribute zero. Unsigned wrap represents
         * signed strides exactly because every final address fits in u32.
         */
        auto remaining = index;
        auto offset    = field(kViewOrigin);
        for (std::uint32_t n = 4; n > 1; --n) {
            const auto extent = field(kViewExtent + n - 1);
            offset            = offset + (remaining % extent) * field(kViewStride + n - 1);
            remaining         = remaining / extent;
        }
        address.Set(offset + remaining * field(kViewStride));
    });
    return address.Get();
}

/**
 * @brief Resolve logical storage access before emitting a physical load or store.
 * @param op Read or write.
 * @param args Binding, logical index and optional stored scalar.
 * @return Loaded value or write statement.
 * @throws std::logic_error For invalid access types or potentially racing indices.
 */
Value Access(Op op, std::initializer_list<Value> args) {
    /*
     * Validate every operand before adding address calculations to the graph.
     */
    auto&       context   = Recording::Current();
    const auto  first     = args.begin();
    const auto  array     = first[0];
    const auto  index     = first[1];
    const auto  binding   = context.Resolve(array).op_;
    const auto& subscript = context.Resolve(index);
    if (subscript.type_ != "u32") {
        throw std::logic_error("Array indices must be unsigned");
    }
    if (op == Op::LOAD && binding == Op::INPUT) {
        /*
         * Dense lanes and loop counters are bounded by the launch. Other
         * gathers can address any element of an independently sized input.
         */
        if (subscript.op_ == Op::TID || subscript.op_ == Op::LOOP) {
            return context.Append(op, "f32", args, 0);
        }
        const auto valid  = index < Size(array);
        const auto safe   = Select(valid, index, UInt(0));
        const auto sample = context.Append(Op::LOAD, "f32", std::array{array, safe}, 0);
        return Select(valid, sample, Constant(0));
    }
    if (binding != Op::BUFFER || subscript.op_ != Op::TID) {
        throw std::logic_error("Writable arrays require the current thread index");
    }
    if (op == Op::STORE && context.Resolve(first[2]).type_ != "f32") {
        throw std::logic_error("Expected a float array element");
    }
    return context.Append(op, op == Op::LOAD ? "f32" : "void", args, 0);
}

}

namespace {
/**
 * @brief Compute the correctly rounded cube root using only portable unsigned words.
 * @param x Source binary32 value.
 * @return Real cube root with signed zero and nonfinite inputs preserved.
 * @throws std::logic_error On invalid operands.
 */
Value CubeRoot(Value x) {
    const auto bits      = AsUInt(x);
    const auto magnitude = bits & UInt(0x7fffffffu);
    const auto exponent  = magnitude >> UInt(23);
    auto       filled    = magnitude;
    for (auto shift : {1u, 2u, 4u, 8u, 16u}) {
        filled = filled | (filled >> UInt(shift));
    }
    const auto normalize = Select(exponent < UInt(1), UInt(24) - BitCount(filled), UInt(0));
    const auto m         = ((magnitude & UInt(0x7fffffu)) << normalize) | UInt(0x800000u);
    /*
     * Bias the exponent by 150 so division by three is unsigned and exact.
     * For significand M, extract 25 root digits of M * 2^(49 + e % 3).
     * Only the high 32 bits of this 75-bit radicand can be nonzero.
     */
    const auto e      = Select(exponent < UInt(1), UInt(1), exponent) + UInt(23) - normalize;
    const auto stream = Local(m << (UInt(6) + e % UInt(3)));
    const auto zero   = UInt(0);
    const auto one    = UInt(1);
    using Pair        = std::array<Value, 2>;
    const auto add    = [&](Pair a, Pair b) {
        const auto low = a[0] + b[0];
        return Pair{low, a[1] + b[1] + Select(low < a[0], one, zero)};
    };
    const auto shift = [](Pair a, unsigned n) {
        return Pair{a[0] << UInt(n), (a[1] << UInt(n)) | (a[0] >> UInt(32 - n))};
    };
    const auto root = Local(zero);
    const Pair square{Local(zero), Local(zero)};
    const Pair remainder{Local(zero), Local(zero)};
    ForRange(UInt(25), [&](Value) {
        /*
         * Each three input bits append one root digit. Compare the residual
         * with (v+1)^3 - v^3, maintaining v^2 to avoid a wide multiply.
         */
        const auto input  = stream.Get();
        const auto v      = root.Get() << one;
        const auto s      = shift({square[0].Get(), square[1].Get()}, 2);
        auto       d      = shift({remainder[0].Get(), remainder[1].Get()}, 3);
        d[0]              = d[0] | (input >> UInt(29));
        const auto delta  = add(add(s, shift(s, 1)), {v * UInt(3) + one, zero});
        const auto borrow = Select(d[0] < delta[0], one, zero);
        const auto digit =
            Select(d[1] < delta[1], zero, Select(delta[1] < d[1], one, one - borrow));
        const auto take = zero < digit;
        const auto next = add(s, {Select(take, v + v + one, zero), zero});
        stream.Set(input << UInt(3));
        root.Set(v + digit);
        square[0].Set(next[0]);
        square[1].Set(next[1]);
        remainder[0].Set(Select(take, d[0] - delta[0], d[0]));
        remainder[1].Set(Select(take, d[1] - delta[1] - borrow, d[1]));
    });
    /*
     * An odd cube cannot equal this even radicand, so the guard digit
     * always resolves rounding. Addition handles a significand carry.
     */
    const auto rounded = (root.Get() + one) >> one;
    const auto result =
        (((e / UInt(3) + UInt(76)) << UInt(23)) + rounded) | (bits & UInt(0x80000000u));
    const auto special = Select(UInt(0x7f800000u) < magnitude, bits | UInt(0x400000u), bits);
    return AsFloat(Select(magnitude < one, bits, Select(exponent < UInt(255), result, special)));
}

}

/**
 * @brief Lower logical array accesses for independently sized or strided device bindings.
 * @param kernel Validated kernel with logical array indices.
 * @return A device program with physical offsets and guarded input reads.
 * @throws std::logic_error For invalid graph structure.
 */
Kernel Recording::LowerViews(const Kernel& kernel) {
    return Rewrite(kernel, Pass::VIEWS);
}

/**
 * @brief Guard accesses while leaving exchanges outside divergent control flow.
 * @param kernel Logical program before view address lowering.
 * @return Program with neutral reads and suppressed writes for padding lanes.
 * @throws std::logic_error On invalid graph structure.
 */
Kernel Recording::MaskTail(const Kernel& kernel) {
    return Rewrite(kernel, Pass::TAIL);
}

/**
 * @brief Split a workgroup at exchanges without starting one host thread per lane.
 * @param kernel Validated graph after optional view address expansion.
 * @return A group loop body using private storage for live lane values.
 * @throws std::logic_error If a non-scalar definition crosses a barrier.
 */
Kernel Recording::LowerGroups(const Kernel& kernel) {
    Recording target;
    target.kernel_             = kernel;
    target.kernel_.collective_ = false;
    /*
     * Explicit shared storage lives before the recyclable registers.
     * An exchange-only kernel already uses the peer's spilled register.
     */
    const auto shared       = kernel.GroupWords() > kGroupSize ? kernel.GroupWords() : 0;
    const auto privateWords = kernel.ScratchWords();
    if (privateWords > (UINT32_MAX - shared) / kGroupSize) {
        throw std::logic_error("Private workgroup scratch exceeds 32-bit addressing");
    }
    target.kernel_.scratch_words_ = shared + privateWords * kGroupSize;
    target.kernel_.group_words_   = 0;
    auto& output                  = target.kernel_.graph_.nodes_;
    output.clear();
    const auto               nodes = kernel.Nodes();
    std::vector<Value>       remap(nodes.size());
    std::vector<std::size_t> last(nodes.size()), slots(nodes.size(), SIZE_MAX), free;
    const auto               bound = [](Op op) {
        return op == Op::INPUT || op == Op::BUFFER || op == Op::TABLE || op == Op::ATOMIC_BUFFER;
    };

    /*
     * Hoist array handles and find the last reader of each scalar. Bindings
     * keep their original slots even when declared after the first exchange.
     */
    for (std::size_t pc = 0; pc < nodes.size(); ++pc) {
        if (bound(nodes[pc].op_)) {
            remap[pc] = {target.token_, output.size()};
            output.push_back(nodes[pc]);
        }
        for (auto arg : nodes[pc].inputs_) {
            last[arg] = pc;
        }
    }

    const auto               base  = Tid() * UInt(kGroupSize);
    const auto               width = UInt(kGroupSize);
    std::vector<std::size_t> imported(nodes.size(), SIZE_MAX);
    for (std::size_t begin = 0; begin < nodes.size();) {
        auto end = begin + 1;
        while (end < nodes.size() && nodes[end].op_ != Op::EXCHANGE &&
               nodes[end].op_ != Op::GROUP_BARRIER) {
            ++end;
        }
        std::vector<std::size_t> release;
        ForRange(width, [&](Value lane) {
            const auto root = target.block_;

            /*
             * The same worker executes every lane in successive phases.
             * Keep private arrays disjoint from shared words and from each
             * other. Lane offsets stay stable across all barriers.
             */
            const auto laneBase =
                privateWords ? lane * UInt(static_cast<std::uint32_t>(privateWords)) : Value{};
            const auto load = [&](std::size_t id, Value index) {
                return target.Append(Op::RELOAD, "u32", {&index, 1}, slots[id]);
            };
            const auto save = [&](std::size_t id) {
                auto value = remap[id];
                if (nodes[id].op_ == Op::LOCAL) {
                    value = value.Get();
                }
                const auto& type = target.Resolve(value).type_;
                if (type == "f32") {
                    value = AsUInt(value);
                } else if (type == "bool") {
                    value = Select(value, UInt(1), UInt(0));
                } else if (type != "u32") {
                    throw std::logic_error("Unsupported live value across tile exchange");
                }
                target.Append(Op::SPILL, "void", std::array{lane, value}, slots[id]);
            };

            /*
             * Restore each imported register at most once, before entering
             * nested control flow. The first operand of an exchange is read
             * directly at the requested peer's index.
             */
            std::vector<std::size_t> locals;
            for (auto pc = begin; pc < end; ++pc) {
                const auto& node  = nodes[pc];
                const auto  first = node.op_ == Op::EXCHANGE ? 1u : 0u;
                for (auto j = first; j < node.inputs_.size(); ++j) {
                    const auto id = node.inputs_[j];
                    if (id >= begin || bound(nodes[id].op_) || imported[id] == begin) {
                        continue;
                    }
                    imported[id]      = begin;
                    auto        value = load(id, lane);
                    const auto& type  = nodes[id].type_;
                    if (type == "f32" || type == "local<f32>") {
                        value = AsFloat(value);
                    } else if (type == "bool") {
                        value = UInt(0) < value;
                    }
                    if (nodes[id].op_ == Op::LOCAL) {
                        value = Local(value);
                        if (last[id] >= end) {
                            locals.push_back(id);
                        }
                    }
                    remap[id] = value;
                }
            }

            for (auto pc = begin; pc < end; ++pc) {
                auto node = nodes[pc];
                if (bound(node.op_) || node.op_ == Op::GROUP_BARRIER) {
                    continue;
                }
                const bool perLane = node.op_ == Op::SPILL || node.op_ == Op::RELOAD;
                if (node.op_ == Op::GROUP_LOAD) {
                    node.op_ = Op::RELOAD;
                } else if (node.op_ == Op::GROUP_STORE) {
                    node.op_ = Op::SPILL;
                }
                target.block_ = node.block_ ? remap[node.block_ - 1].index_ + 1 : root;
                if (node.op_ == Op::TID) {
                    remap[pc] = base + lane;
                } else if (node.op_ == Op::EXCHANGE) {
                    remap[pc] = load(node.inputs_[0], remap[node.inputs_[1]]);
                } else {
                    node.block_ = target.block_;
                    for (auto& id : node.inputs_) {
                        id = remap[id].index_;
                    }
                    if (perLane) {
                        const auto index = Value{target.token_, node.inputs_[0]};
                        node.inputs_[0]  = (laneBase + index).index_;
                        node.data_ += shared;
                    }
                    if (node.op_ == Op::TEST || node.op_ == Op::END) {
                        node.data_ = remap[node.data_].index_;
                        if (node.op_ == Op::END) {
                            output[node.data_].data_ = output.size();
                        }
                    }
                    remap[pc] = {target.token_, output.size()};
                    output.push_back(std::move(node));
                }
            }
            target.block_ = root;
            for (auto id : locals) {
                save(id);
            }
            for (auto pc = begin; pc < end; ++pc) {
                if (last[pc] >= end && !bound(nodes[pc].op_)) {
                    if (free.empty()) {
                        slots[pc] = target.kernel_.scratch_words_;
                        target.kernel_.scratch_words_ += kGroupSize;
                    } else {
                        slots[pc] = free.back();
                        free.pop_back();
                    }
                    save(pc);
                }
                for (auto id : nodes[pc].inputs_) {
                    if (last[id] == pc && slots[id] != SIZE_MAX) {
                        release.push_back(slots[id]);
                        slots[id] = SIZE_MAX;
                    }
                }
            }
        });

        /*
         * Keep the previous snapshot immutable for the whole lane loop.
         * A later lane may read the very first lane's value.
         */
        free.insert(free.end(), release.begin(), release.end());
        begin = end;
    }
    return std::move(target.kernel_);
}

/**
 * @brief Replay a graph to expand math, guard inactive lanes or lower view addresses.
 * @param kernel Logical program with checked edges.
 * @param pass One rewrite applied in a separate recording context.
 * @param gradual Sorted instruction indices requiring gradual underflow during math lowering.
 * @return Program with remapped control flow and dependencies.
 * @throws std::logic_error On invalid graph structure.
 */
Kernel Recording::Rewrite(const Kernel& kernel, Pass pass, std::span<const std::size_t> gradual) {
    /*
     * Replay the frozen IR without running user callbacks. Translate operand
     * indices and both ends of nested control regions.
     */
    Recording target;
    target.kernel_ = kernel;
    auto& nodes    = target.kernel_.graph_.nodes_;
    nodes.clear();
    std::vector<Value> remap;
    remap.reserve(kernel.Nodes().size());
    /*
     * Portable programs lower double arithmetic into unsigned word
     * operations. Host mode retains typed calls through all layout passes.
     * Both modes still need binary32 extrema routing and exact roots.
     */
    const bool           portable      = pass == Pass::MATH && kernel.Math() == MathMode::PORTABLE;
    const auto           activeLane    = pass == Pass::TAIL ? Tid() < Count() : Value{};
    std::size_t          previousInput = SIZE_MAX, previousBlock = SIZE_MAX;
    bool                 previousPaired = false;
    std::array<Value, 3> pair{};
    /*
     * Forward and reverse expressions often request both hyperbolic
     * functions of the same input. Never share across lexical blocks.
     */
    std::size_t          hyperInput = SIZE_MAX, hyperBlock = SIZE_MAX;
    std::array<Value, 3> hyper{};
    /*
     * Both error functions use the same small tail before rounding.
     */
    std::size_t          errorInput = SIZE_MAX, errorBlock = SIZE_MAX;
    std::array<Value, 2> gauss{};
    /*
     * Delay pure binary64 operations until a word is observed outside
     * the group. Keep branches and loop boundaries in their original order.
     */
    std::vector<std::size_t> pending, last;
    const auto               flush = [&] {
        LowerBinary64(kernel.Nodes(), pending, remap, last, kernel.ScratchWords());
        pending.clear();
    };
    for (const auto& source : kernel.Nodes()) {
        target.block_ = source.block_ ? remap[source.block_ - 1].index_ + 1 : 0;
        if (portable && source.op_ == Op::CALL && source.type_ == "f64") {
            if (last.empty()) {
                last.resize(kernel.Nodes().size());
                for (std::size_t i = 0; i < last.size(); ++i) {
                    for (auto arg : kernel.Nodes()[i].inputs_) {
                        last[arg] = i;
                    }
                }
            }
            if (pending.size() == 128) {
                flush();
            }
            for (std::size_t i = 0; i < source.inputs_.size(); i += 2) {
                const auto lo = source.inputs_[i], hi = source.inputs_[i + 1];
                if ((!remap[lo].recording_ || !remap[hi].recording_) &&
                    (hi != lo + 1 || remap[lo].recording_ || remap[hi].recording_ ||
                     kernel.Nodes()[lo].op_ != Op::RESULT || kernel.Nodes()[lo].data_ != 0)) {
                    flush();
                    break;
                }
            }
            pending.push_back(remap.size());
            remap.push_back({});
            continue;
        }
        if (!pending.empty()) {
            if (source.op_ == Op::RESULT && source.inputs_[0] == pending.back()) {
                remap.push_back({});
                continue;
            }
            if (source.op_ == Op::END || source.op_ == Op::TEST || source.op_ == Op::IF ||
                source.op_ == Op::WHILE || source.op_ == Op::LOOP ||
                source.op_ == Op::GROUP_BARRIER ||
                std::ranges::any_of(
                    source.inputs_, [&](auto id) { return !remap[id].recording_; })) {
                flush();
            }
        }
        /*
         * Every physical lane must reach every barrier. Predicating only
         * memory operations keeps the exchange network uniform. A masked
         * load supplies zero and an inactive atomic never touches storage.
         */
        if (pass == Pass::TAIL && source.op_ == Op::BREAKPOINT) {
            If(activeLane, [&] { target.Append(Op::BREAKPOINT, "void", {}, 0); });
            remap.push_back(Value{});
            continue;
        }
        if (pass == Pass::TAIL && (source.op_ == Op::LOAD || source.op_ == Op::STORE ||
                                   source.op_ == Op::ATOMIC || source.op_ == Op::ATOMIC_LOAD)) {
            std::vector<Value> args;
            for (auto id : source.inputs_) {
                args.push_back(remap[id]);
            }
            const bool store = source.op_ == Op::STORE;
            const auto result =
                store ? Value{} : Local(source.op_ == Op::LOAD ? Constant(0) : UInt(0));
            If(activeLane, [&] {
                const auto value = target.Append(source.op_, source.type_, args, source.data_);
                if (!store) {
                    result.Set(value);
                }
            });
            remap.push_back(store ? Value{} : result.Get());
            continue;
        }
        if (pass == Pass::TAIL && source.op_ == Op::TEST) {
            const auto condition = Select(remap[source.inputs_[0]], UInt(1), UInt(0));
            const auto enter     = UInt(0) < Select(activeLane, condition, UInt(0));
            remap.push_back(
                target.Append(Op::TEST, "void", {&enter, 1}, remap[source.data_].index_));
            continue;
        }
        if (pass == Pass::MATH && (source.op_ == Op::MIN || source.op_ == Op::MAX)) {
            /*
             * Native extrema can erase negative zero or flush tiny inputs.
             * Warp CPU preserves the left bits on equal numbers and two
             * quiet NaNs. Its derivative uses a distinct right-tie rule.
             */
            const auto a = remap[source.inputs_[0]], b = remap[source.inputs_[1]];
            const auto x = AsUInt(a), y = AsUInt(b);
            const auto first = OrderKey(x), second = OrderKey(y);
            const auto left   = source.op_ == Op::MIN ? first <= second : second <= first;
            const auto winner = Select(left, x, y);
            remap.push_back(AsFloat(Select(IsNan(b), x, Select(IsNan(a), y, winner))));
            continue;
        }
        if (portable &&
            (source.op_ == Op::LOG || source.op_ == Op::LOG2 || source.op_ == Op::LOG10)) {
            remap.push_back(Logarithm(remap[source.inputs_[0]], source.op_));
            continue;
        }
        if (portable && source.op_ == Op::EXP) {
            remap.push_back(Exponential(remap[source.inputs_[0]]));
            continue;
        }
        if (portable && source.op_ == Op::POW) {
            remap.push_back(Power(remap[source.inputs_[0]], remap[source.inputs_[1]]));
            continue;
        }
        if (portable &&
            (source.op_ == Op::SINH || source.op_ == Op::COSH || source.op_ == Op::TANH)) {
            const auto input = source.inputs_[0];
            if (input != hyperInput || target.block_ != hyperBlock) {
                hyper      = Hyperbolic(remap[input]);
                hyperInput = input;
                hyperBlock = target.block_;
            }
            remap.push_back(hyper[source.op_ == Op::SINH ? 0 : source.op_ == Op::COSH ? 1 : 2]);
            continue;
        }
        if (pass == Pass::MATH && (source.op_ == Op::ACOS || source.op_ == Op::ASIN)) {
            /*
             * The forward functions clamp before evaluating the arc.
             * Their adjoints still inspect the original, unclamped operand.
             *
             * Clamp by magnitude bits. OpenCL min/max can drop the sign
             * of -0 here, which would change asin(-0) after narrowing.
             * A quiet NaN selects -1 at max. A signaling NaN quiets at
             * max and selects +1 at the subsequent min on Warp CPU.
             */
            const auto bits      = AsUInt(remap[source.inputs_[0]]);
            const auto magnitude = bits & UInt(0x7fffffffu);
            const auto bound     = (bits & UInt(0x80000000u)) | UInt(0x3f800000u);
            const auto nan =
                Select(magnitude < UInt(0x7fc00000u), UInt(0x3f800000u), UInt(0xbf800000u));
            const auto x = AsFloat(Select(
                magnitude < UInt(0x3f800001u),
                bits,
                Select(UInt(0x7f800000u) < magnitude, nan, bound)));
            if (!portable) {
                remap.push_back(source.op_ == Op::ACOS ? Acos(x) : Asin(x));
                continue;
            }
            remap.push_back(Arc(x, source.op_ == Op::ACOS));
            continue;
        }
        if (pass == Pass::MATH && source.op_ == Op::SQRT) {
            /*
             * Some GPU units flush subnormal inputs to zero. For positive
             * subnormals compute sqrt(2 * significand) * 2^-75 instead.
             */
            const auto x          = remap[source.inputs_[0]];
            const auto bits       = AsUInt(x);
            const auto subnormal  = (bits - UInt(1)) < UInt(0x7fffffu);
            const auto normalized = Select(subnormal, Float(bits << UInt(1)), x);
            const auto root       = Sqrt(normalized);
            const auto result     = Select(subnormal, root * 0x1p-75f, root);
            remap.push_back(Select(IsNan(x), AsFloat(bits | UInt(0x400000u)), result));
            continue;
        }
        if (portable && (source.op_ == Op::ATAN || source.op_ == Op::ATAN2)) {
            const auto y = remap[source.inputs_[0]];
            const auto x = source.op_ == Op::ATAN ? Constant(1) : remap[source.inputs_[1]];
            remap.push_back(PolarAngle(y, x, source.op_ == Op::ATAN));
            continue;
        }
        if (portable && (source.op_ == Op::ERF || source.op_ == Op::ERFC)) {
            const auto input = source.inputs_[0];
            if (input != errorInput || target.block_ != errorBlock) {
                gauss      = ErrorFunctions(remap[input]);
                errorInput = input;
                errorBlock = target.block_;
            }
            remap.push_back(gauss[source.op_ == Op::ERF ? 0 : 1]);
            continue;
        }
        if (portable && (source.op_ == Op::ERFINV || source.op_ == Op::ERFCINV)) {
            remap.push_back(
                InverseErrorFunction(remap[source.inputs_[0]], source.op_ == Op::ERFCINV));
            continue;
        }
        if (pass == Pass::MATH && source.op_ == Op::CBRT) {
            remap.push_back(CubeRoot(remap[source.inputs_[0]]));
            continue;
        }
        if (portable && (source.op_ == Op::SIN || source.op_ == Op::COS || source.op_ == Op::TAN)) {
            const auto input  = source.inputs_[0];
            const bool paired = source.data_ == kPairedAngle && source.op_ != Op::TAN;
            if (input != previousInput || target.block_ != previousBlock ||
                paired != previousPaired) {
                pair           = Periodic(remap[input], paired);
                previousPaired = paired;
                previousInput  = input;
                previousBlock  = target.block_;
            }
            remap.push_back(pair[source.op_ == Op::TAN ? 2 : source.op_ == Op::SIN ? 0 : 1]);
            continue;
        }
        if (pass == Pass::VIEWS && (source.op_ == Op::LOAD || source.op_ == Op::STORE)) {
            const auto array   = remap[source.inputs_[0]];
            const auto index   = remap[source.inputs_[1]];
            const auto indexOp = kernel.Nodes()[source.inputs_[1]].op_;
            const bool guard =
                nodes[array.index_].op_ == Op::INPUT && (indexOp == Op::TID || indexOp == Op::LOOP);
            if (source.op_ == Op::STORE) {
                const auto offset = Address(array, index);
                remap.push_back(target.Append(
                    Op::STORE, "void", std::array{array, offset, remap[source.inputs_[2]]}, 0));
            } else {
                /*
                 * Indirect gathers were guarded when recorded. Lane and loop
                 * reads need a guard only when using independent view sizes.
                 */
                const auto valid  = guard ? index < Size(array) : Value{};
                const auto offset = Address(array, guard ? Select(valid, index, UInt(0)) : index);
                const auto read   = target.Append(Op::LOAD, "f32", std::array{array, offset}, 0);
                remap.push_back(guard ? Select(valid, read, Constant(0)) : read);
            }
            continue;
        }

        /*
         * Original references always point backwards except the closing index
         * of a region, which is patched when its terminator is reached.
         */
        auto node   = source;
        node.block_ = target.block_;
        for (auto& arg : node.inputs_) {
            arg = remap[arg].index_;
        }
        if (node.op_ == Op::END || node.op_ == Op::TEST) {
            node.data_ = remap[node.data_].index_;
            if (node.op_ == Op::END) {
                nodes[node.data_].data_ = nodes.size();
            }
        }
        remap.push_back({target.token_, nodes.size()});
        nodes.push_back(std::move(node));

        /*
         * Retain the native instruction for exceptional results. Only
         * later consumers see the restored word. No backend has to add
         * denormal support to the remainder of the graph.
         */
        if (!gradual.empty() && gradual.front() == remap.size() - 1) {
            const auto  left = source.inputs_[0], right = source.inputs_[1];
            const auto& operand = kernel.Nodes()[left];
            const auto  initial = operand.op_ == Op::LITERAL && operand.data_ == 0;
            remap.back()        = Guarded::RestorePolarStep(
                source.op_, remap[left], remap[right], remap.back(), initial);
            gradual = gradual.subspan(1);
        }
    }
    if (!gradual.empty()) {
        throw std::logic_error("Unresolved polar derivative step");
    }
    flush();
    return std::move(target.kernel_);
}

/**
 * @brief Check the built-in signatures used by expression factories.
 * @param op Scalar or storage operation.
 * @param args Ordered source handles.
 * @return The result or a void statement.
 * @throws std::logic_error On invalid operands.
 */
Value Emit(Op op, std::initializer_list<Value> args) {
    /*
     * Only fixed-arity factories call this path. Variable arity belongs to Invoke.
     */
    auto& context = Recording::Current();

    /*
     * Keep the scalar path free of shape allocation and RTTI. Only
     * recording-local handles carry aggregate or fixed-width operands.
     */
    bool integer = false, narrow = false, wide = false;
    for (const auto value : args) {
        if (context.IsObject(value)) {
            if (context.Holds<LinearRef>(value)) {
                return LinearOp(op, args);
            }
            if (IsTile(value)) {
                return TileOp(op, args);
            }
            integer |= IsTaggedInteger(value);
            narrow |= IsFloat16(value);
            wide |= IsFloat64(value);
        }
    }

    /*
     * Check all operands for a vector first. A tagged scalar on the
     * left of a multiplication or division can scale a whole vector.
     */
    if (wide) {
        return Float64Op(op, args);
    }
    if (narrow) {
        return Float16Op(op, args);
    }
    if (integer) {
        return IntegerOp(op, args);
    }

    /*
     * Unsigned arithmetic preserves every bit across addresses and random states.
     * Do not implicitly mix floating and integer operands.
     */
    const auto  isUint = [&](Value v) { return context.Resolve(v).type_ == "u32"; };
    const auto* first  = args.begin();
    if ((op == Op::NEG || op == Op::ABS || op == Op::MIN || op == Op::MAX) && isUint(*first)) {
        return IntegerOp(op, args);
    }
    if (op == Op::REM && !isUint(*first)) {
        return Fmod(first[0], first[1]);
    }
    if (op == Op::LOAD || op == Op::STORE) {
        return Access(op, args);
    }
    if (op == Op::TABLE_SIZE || op == Op::READ_WORD) {
        const auto& table = context.Resolve(*first);
        if (table.op_ == Op::ATOMIC_BUFFER) {
            /*
             * Device-built tables use the same read API as packed immutable
             * words. Guard before loading because selection is eager.
             */
            const auto length = UInt(context.Program().AtomicLengths()[table.data_]);
            if (op == Op::TABLE_SIZE) {
                return length;
            }
            if (!isUint(first[1])) {
                throw std::logic_error("Expected unsigned word index");
            }
            const auto valid = first[1] < length;
            const auto safe  = Select(valid, first[1], UInt(0));
            const auto word = context.Append(Op::ATOMIC_LOAD, "u32", std::array{first[0], safe}, 0);
            return Select(valid, word, UInt(0));
        }
        if (table.op_ != Op::TABLE || (op == Op::READ_WORD && !isUint(first[1]))) {
            throw std::logic_error("Expected a word table and unsigned index");
        }
        return context.Append(op, "u32", args, table.data_);
    }
    if (op == Op::GET || op == Op::SET) {
        const auto& target = context.Resolve(*first);
        if (target.op_ == Op::LOCAL && target.type_ == "local<u32>") {
            if (op == Op::SET && !isUint(first[1])) {
                throw std::logic_error("Expected unsigned local assignment");
            }
            return context.Append(op, op == Op::GET ? "u32" : "void", args, 0);
        }
    }
    if (op == Op::LOCAL && isUint(*first)) {
        return context.Append(op, "local<u32>", args, 0);
    }
    if (op == Op::SELECT && isUint(first[1])) {
        if (context.Resolve(*first).type_ != "bool" || !isUint(first[2])) {
            throw std::logic_error("Mismatched select operands");
        }
        return context.Append(op, "u32", args, 0);
    }
    const bool bits = op == Op::BIT_AND || op == Op::BIT_OR || op == Op::BIT_XOR || op == Op::SHL ||
                      op == Op::SHR || op == Op::REM;
    const bool numeric = op == Op::ADD || op == Op::SUB || op == Op::MUL || op == Op::DIV ||
                         op == Op::LT || op == Op::LE;
    if (bits || (numeric && isUint(*first))) {
        if (!isUint(*first) || !isUint(first[1])) {
            throw std::logic_error("Expected two unsigned operands");
        }
        return context.Append(op, (op == Op::LT || op == Op::LE) ? "bool" : "u32", args, 0);
    }

    std::string_view type = "f32";
    std::size_t      slot = 0;
    for (auto arg : args) {
        const auto&      input    = context.Resolve(arg);
        std::string_view expected = "f32";
        if (op == Op::CAST || op == Op::AS_FLOAT) {
            expected = "u32";
        } else if (op == Op::SELECT && !slot) {
            expected = "bool";
        } else if ((op == Op::GET || op == Op::SET) && !slot) {
            if (input.op_ != Op::LOCAL) {
                throw std::logic_error("Expected a local variable");
            }
            expected = "local<f32>";
        }
        if (input.type_ != expected) {
            throw std::logic_error("Unexpected node operand type");
        }
        ++slot;
    }

    /*
     * Keep addressable storage distinct from snapshots of its contents.
     */
    switch (op) {
    case Op::TID:
    case Op::AS_UINT:
    case Op::TO_UINT:
    case Op::COUNT:   type = "u32"; break;
    case Op::LOCAL:   type = "local<f32>"; break;
    case Op::LT:
    case Op::LE:      type = "bool"; break;
    case Op::STORE:
    case Op::SET:     type = "void"; break;
    default:          break;
    }
    return context.Append(op, type, args, 0);
}

}  // namespace XOS::Parallix::Detail
