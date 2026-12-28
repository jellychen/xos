/**
 * @file conditional.cc
 * @brief Conditional constant propagation for non-SSA register programs.
 */

#include "passes.h"

#include "../operation.h"
#include "effects.h"

#include <bit>
#include <memory>
#include <new>

namespace XOS::ASM::Detail {
namespace {

/**
 * @brief At a reachable point every register is either an exact word or varying.
 */
class Facts {
public:

    /**
     * @brief Bit set for each exact value. The incoming four arguments are unknown.
     */
    Word known_ = ~Word{15};

    /**
     * @brief Register words, meaningful only at positions selected by known_.
     */
    Word values_[64]{};

    /**
     * @brief Merge only executable incoming edges, dropping conflicting facts permanently.
     * @param other Facts from another executable incoming edge.
     * @return True if this merge removed any known value.
     */
    bool Intersect(const Facts& other) noexcept {
        const Word old = known_;
        known_ &= other.known_;
        for (Word bits = known_; bits; bits &= bits - 1) {
            const auto r = std::countr_zero(bits);
            if (values_[r] != other.values_[r]) {
                known_ &= ~Bit(r);
            }
        }
        return old != known_;
    }

    /**
     * @brief Use the evaluator for exact integer semantics. Defer rewriting until convergence.
     * @param ins Validated instruction updated in place when a rewrite is safe.
     * @param rewrite True only after propagation has reached a fixed point.
     */
    void Transfer(Instruction& ins, bool rewrite) noexcept {
        const Word written = Writes(ins);
        if (IsPure(ins.opcode_) && !(Reads(ins) & ~known_)) {
            Resolve(ins.opcode_)(values_, Pack(ins), ins.value_);
            known_ |= written;
            if (rewrite) {
                ins = {Opcode::CONSTANT, ins.destination_, 0, 0, values_[ins.destination_]};
            }
        } else {
            known_ &= ~written;
        }
    }
};

/**
 * @brief Only labels and the entry need persistent state.
 */
struct Block {
    /**
     * @brief Merged entry facts, first instruction and next block in the worklist.
     */
    Facts       input_;
    std::size_t start_ = 0;
    std::size_t next_  = SIZE_MAX;

    /**
     * @brief Whether this block has a feasible predecessor and whether a visit is queued.
     */
    bool reached_ = false;
    bool pending_ = false;
};

}

/**
 * @brief Follow feasible edges to a fixed point before pruning constant branches.
 * @details Mutable registers merge at labels. A back edge can invalidate a fact
 * and expose the previously untaken edge. No instruction is changed during analysis.
 * @param program Validated mutable program rewritten after convergence.
 * @param targets Resolved branch destinations, null for straight-line programs.
 */
void PropagateConstants(std::span<Instruction> program, const std::size_t* targets) noexcept {
    using enum Opcode;
    std::size_t count = 1;
    for (std::size_t i = 1; i < program.size(); ++i) {
        count += program[i].opcode_ == LABEL;
    }

    /*
     * Bound optional storage in the JIT. Large functions retain local folding.
     */
    if (count > 4096) {
        return;
    }
    std::unique_ptr<Block[]>         blocks(new (std::nothrow) Block[count]);
    std::unique_ptr<std::uint32_t[]> ids(new (std::nothrow) std::uint32_t[program.size()]);
    if (!blocks || !ids) {
        return;
    }
    ids[0]           = 0;
    std::uint32_t id = 0;
    for (std::size_t i = 1; i < program.size(); ++i) {
        if (program[i].opcode_ == LABEL) {
            ids[i]            = ++id;
            blocks[id].start_ = i;
        }
    }
    std::size_t head  = SIZE_MAX;
    const auto  merge = [&](std::size_t pc, const Facts& state) {
        auto& block = blocks[ids[pc]];
        if (!block.reached_) {
            block.input_   = state;
            block.reached_ = true;
        } else if (!block.input_.Intersect(state)) {
            return;
        }
        if (!block.pending_) {
            block.pending_ = true;
            block.next_    = head;
            head           = ids[pc];
        }
    };
    const auto visit = [&](const Block& block, bool rewrite) {
        Facts state = block.input_;
        for (auto i = block.start_; i < program.size(); ++i) {
            auto&      ins = program[i];
            const auto op  = ins.opcode_;
            if (i != block.start_ && op == LABEL) {
                if (!rewrite) {
                    merge(i, state);
                }
                break;
            }
            if (IsBranch(op)) {
                const bool known = op == JUMP || (state.known_ & Bit(ins.left_));
                const bool taken =
                    op == JUMP || ((state.values_[ins.left_] == 0) == (op == JUMP_ZERO));
                if (!rewrite && (!known || taken)) {
                    merge(targets[i], state);
                }
                if (rewrite && known) {
                    ins = taken ? Instruction{JUMP, 0, 0, 0, ins.value_} : Instruction{};
                }
                if (known && taken) {
                    break;
                }
            } else if (Stops(op)) {
                break;
            } else {
                state.Transfer(ins, rewrite);
            }
        }
    };
    merge(0, Facts{});
    while (head != SIZE_MAX) {
        auto& block    = blocks[head];
        head           = block.next_;
        block.pending_ = false;
        visit(block, false);
    }
    for (std::size_t i = 0; i < count; ++i) {
        if (blocks[i].reached_) {
            visit(blocks[i], true);
        }
    }
}

}
