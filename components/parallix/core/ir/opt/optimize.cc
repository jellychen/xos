/**
 * @file optimize.cc
 * @brief Reduce exact scalar expressions before final instruction compaction.
 */

#include "optimize.h"

#include "expression-pass.h"

#include <algorithm>
#include <bit>
#include <memory>
#include <memory_resource>
#include <cstdint>
#include <optional>
#include <cmath>
#include <limits>

namespace XOS::Parallix::Detail {
namespace {

/**
 * @brief Evaluate a pure unsigned expression using the same wrap and zero rules as the devices.
 * @param op Primitive operation.
 * @param a Left word.
 * @param b Right word.
 * @return Exact result or an empty optional for unsupported operations.
 */
std::optional<std::uint32_t> Fold(Op op, std::uint32_t a, std::uint32_t b) noexcept {
    switch (op) {
    case Op::ADD:     return a + b;
    case Op::SUB:     return a - b;
    case Op::MUL:     return a * b;
    case Op::DIV:     return b ? a / b : 0u;
    case Op::REM:     return b ? a % b : 0u;
    case Op::BIT_AND: return a & b;
    case Op::BIT_OR:  return a | b;
    case Op::BIT_XOR: return a ^ b;
    case Op::SHL:     return a << (b & 31u);
    case Op::SHR:     return a >> (b & 31u);
    default:          return {};
    }
}

/**
 * @brief Precompute exactly representable normal binary32 arithmetic.
 * @param op Arithmetic operation.
 * @param left First binary32 word.
 * @param right Second binary32 word.
 * @return Literal bits when the result is independent of rounding and denormal modes.
 */
std::optional<std::uint32_t> ExactFloat(Op op, std::uint32_t left, std::uint32_t right) noexcept {
    const auto x = (left >> 23) & 255u;
    const auto y = (right >> 23) & 255u;
    if (!x || !y || x == 255 || y == 255) {
        return {};
    }
    /*
     * Products need at most 48 bits. Bound alignment for sums to 52
     * bits and divide only by powers of two. All intermediates are
     * exact normal doubles, including results beyond binary32 range.
     */
    const double a = std::bit_cast<float>(left);
    const double b = std::bit_cast<float>(right);
    double       result;
    switch (op) {
    case Op::ADD:
    case Op::SUB:
        if (x > y + 28 || y > x + 28) {
            return {};
        }
        result = op == Op::ADD ? a + b : a - b;
        break;
    case Op::MUL: result = a * b; break;
    case Op::DIV:
        if (right & 0x7fffffu) {
            return {};
        }
        result = a / b;
        break;
    default: return {};
    }
    /*
     * Leave signed zero, subnormal, overflow and rounded values to
     * the runtime. Inspect discarded mantissa bits before narrowing.
     */
    if (std::abs(result) < std::numeric_limits<float>::min() ||
        std::abs(result) > std::numeric_limits<float>::max() ||
        (std::bit_cast<std::uint64_t>(result) & ((1ull << 29) - 1))) {
        return {};
    }
    return std::bit_cast<std::uint32_t>(static_cast<float>(result));
}

/**
 * @brief Forward exact unsigned identities and fold scalar literal pairs.
 * @param nodes Ordered instructions with resolved earlier inputs.
 * @param index Current instruction.
 * @return Equivalent producer, or the original position.
 */
std::size_t Simplify(std::span<Node> nodes, std::size_t index) {
    auto&       node = nodes[index];
    const auto& args = node.inputs_;
    if (node.op_ == Op::SELECT && args[1] == args[2]) {
        return args[1];
    }
    if (args.size() != 2) {
        return index;
    }
    const auto& a = nodes[args[0]];
    const auto& b = nodes[args[1]];
    if (node.type_ == "f32" && a.op_ == Op::LITERAL && b.op_ == Op::LITERAL) {
        if (const auto value = ExactFloat(node.op_, a.data_, b.data_)) {
            node.op_         = Op::LITERAL;
            node.data_       = *value;
            node.nan_inputs_ = 0;
            node.inputs_.clear();
        }
    } else if (node.type_ == "u32" && b.op_ == Op::UINT) {
        const auto word = static_cast<std::uint32_t>(b.data_);
        if (a.op_ == Op::UINT) {
            if (const auto value = Fold(node.op_, a.data_, word)) {
                node.op_   = Op::UINT;
                node.data_ = *value;
                node.inputs_.clear();
            }
        } else {
            switch (node.op_) {
            case Op::ADD:
            case Op::SUB:
            case Op::BIT_OR:
            case Op::BIT_XOR: return word == 0 ? args[0] : index;
            case Op::MUL:
            case Op::DIV:     return word == 1 ? args[0] : index;
            case Op::BIT_AND: return word == UINT32_MAX ? args[0] : index;
            case Op::SHL:
            case Op::SHR:     return (word & 31u) == 0 ? args[0] : index;
            default:          break;
            }
        }
    }
    return index;
}

}  // namespace

/**
 * @brief Simplify exact scalar arithmetic and share live expressions after differentiation.
 * @param nodes Verified ordered instructions, compacted in place.
 * @throws std::bad_alloc If temporary indexing storage cannot be allocated.
 */
void Optimize(std::vector<Node>& nodes) {
    /*
     * Size all scratch tables up front. A worker keeps one reusable
     * backing block and never retains exceptionally large graphs.
     * Node storage is larger than the scratch cost per node, so these
     * sizes fit for any graph already held in a vector.
     */
    constexpr std::size_t kLimit = 8192;
    constexpr std::size_t kCache = 256 * 1024;
    const auto            slots  = std::bit_ceil(std::min(kLimit, nodes.size()));
    /*
     * Some PMR implementations grow down from the end of the block.
     * Align both ends so the byte flags cannot reduce the space left
     * for aligned words when the graph has an odd number of nodes.
     */
    constexpr auto alignment = alignof(std::size_t);
    const auto     flags     = (nodes.size() + alignment - 1) & ~(alignment - 1);
    const auto     bytes     = sizeof(std::size_t) * (nodes.size() + slots) + flags;
    alignas(std::max_align_t) std::byte local[4096];
    std::span<std::byte>                storage(local);
    std::unique_ptr<std::byte[]>        temporary;
    if (bytes > kCache) {
        temporary = std::make_unique_for_overwrite<std::byte[]>(bytes);
        storage   = {temporary.get(), bytes};
    } else if (bytes > storage.size()) {
        thread_local std::unique_ptr<std::byte[]> pool;
        thread_local std::size_t                  capacity = 0;
        if (capacity < bytes) {
            const auto size = std::bit_ceil(bytes);
            pool            = std::make_unique_for_overwrite<std::byte[]>(size);
            capacity        = size;
        }
        storage = {pool.get(), capacity};
    }
    /*
     * Allocate aligned tables before byte flags. Each span is fully
     * initialized by its pass before any read. No scratch pointer is
     * retained by a compiled graph.
     */
    std::pmr::monotonic_buffer_resource          arena(storage.data(), storage.size());
    std::pmr::polymorphic_allocator<std::size_t> words(&arena);
    std::span<std::size_t>                       remap(words.allocate(nodes.size()), nodes.size());
    std::span<std::size_t>                       candidates(words.allocate(slots), slots);
    std::pmr::vector<std::uint8_t>               uses(nodes.size(), &arena);
    /*
     * Count consumers after forwarding. In particular, a shared
     * divisor can become visible through an eliminated identity.
     */
    for (std::size_t i = 0; i < nodes.size(); ++i) {
        for (auto& input : nodes[i].inputs_) {
            input = remap[input];
        }
        remap[i] = Simplify(nodes, i);
        for (auto input : nodes[i].inputs_) {
            if (uses[input] < 2) {
                ++uses[input];
            }
        }
    }

    for (auto& node : nodes) {
        if (node.type_ != "u32" || (node.op_ != Op::DIV && node.op_ != Op::REM)) {
            continue;
        }
        auto&      b    = nodes[node.inputs_[1]];
        const auto word = static_cast<std::uint32_t>(b.data_);
        if (b.op_ == Op::UINT && uses[node.inputs_[1]] == 1 && std::has_single_bit(word)) {
            /*
             * A private divisor can become a shift count or mask without
             * inserting a new instruction or changing any other consumer.
             */
            if (node.op_ == Op::DIV) {
                node.op_ = Op::SHR;
                b.data_  = std::countr_zero(word);
            } else if (node.op_ == Op::REM) {
                node.op_ = Op::BIT_AND;
                b.data_  = word - 1;
            }
        }
    }
    CompactExpressions(nodes, uses, remap, candidates);
}

}  // namespace XOS::Parallix::Detail
