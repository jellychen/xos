/**
 * @file flow.cc
 * @brief Traces reachable instructions and solves register liveness over cyclic control flow.
 */

#include "passes.h"

#include "checkpoint.h"
#include "effects.h"

#include <memory>
#include <new>

namespace XOS::ASM::Detail {
namespace {

/**
 * @brief Sentinel indices above the validated instruction limit for list ends and idle nodes.
 */
constexpr std::uint32_t kEnd  = UINT32_MAX;
constexpr std::uint32_t kIdle = kEnd - 1;

/**
 * @brief One graph node per original slot. Fallthrough edges use adjacent indices.
 */
struct Point {
    /**
     * @brief Values needed on entry. The backward worklist only adds bits.
     */
    Word live_ = 0;

    /**
     * @brief Head of the incoming jump list and next jump to the same label.
     */
    std::uint32_t first_ = kEnd;
    std::uint32_t next_  = kEnd;

    /**
     * @brief Intrusive worklist link and reachability from the function entry.
     */
    std::uint32_t pending_ = kIdle;
    bool          reached_ = false;
};

/**
 * @brief Represents the graph of a single fixed-layout simplification round.
 */
class Flow {
public:

    /**
     * @brief Borrows fresh per-slot state and the original branch table.
     * @param program Validated slots with labels at stable positions.
     * @param targets Resolved target index of each remaining jump.
     * @param points Zeroed liveness and empty lists for each slot.
     */
    Flow(std::span<Instruction> program, std::size_t* targets, Point* points) noexcept
        : program_(program), targets_(targets), points_(points) {
    }

    /**
     * @brief Identifies executable paths, then removes only provably dead instructions.
     * @param hoist Whether to move proven loop invariants after pruning.
     */
    void Run(bool hoist = false) noexcept {
        /*
         * Both paths of a jump to the next slot are identical. Skip already removed slots.
         */
        std::size_t next = program_.size();
        for (std::size_t i = program_.size(); i-- > 0;) {
            auto& ins = program_[i];
            if (IsBranch(ins.opcode_) && targets_[i] == next) {
                ins = {};
            }
            if (ins.opcode_ != Opcode::NOP) {
                next = i;
            }
        }
        XOS_ASM_CHECKPOINT(FALLTHROUGH, program_, targets_);
        Trace();
        Solve();

        /*
         * Preserve the structural return required by validation even for infinite loops.
         * An unreachable final call must never be introduced into a reachable path.
         */
        for (std::size_t i = 0; i < program_.size(); ++i) {
            auto&       ins   = program_[i];
            const auto& point = points_[i];
            if (!point.reached_ || (ins.opcode_ == Opcode::LABEL && point.first_ == kEnd) ||
                (Discardable(ins.opcode_) && !(After(i) & Writes(ins)))) {
                ins = {};
            }
        }
        if (!points_[program_.size() - 1].reached_) {
            program_.back() = {Opcode::RETURN};
        }
        XOS_ASM_CHECKPOINT(PRUNE, program_, targets_);
        if (hoist) {
            HoistInvariants();
            XOS_ASM_CHECKPOINT(HOIST, program_, targets_);
        }
    }

private:

    /**
     * @brief Move safe integer definitions ahead of a loop with one incoming jump.
     * @details A loop header has only its preheader fallthrough and a single back edge.
     * No other labels may enter the body. A live-in destination would make an early
     * exit or a read before the original definition observable, so reject it.
     */
    void HoistInvariants() noexcept {
        using enum Opcode;
        constexpr std::size_t kLimit = 128;
        for (std::size_t end = 0; end < program_.size(); ++end) {
            if (!IsBranch(program_[end].opcode_)) {
                continue;
            }
            auto header = targets_[end];
            if (header >= end || end - header > kLimit || points_[header].first_ != end ||
                points_[end].next_ != kEnd) {
                continue;
            }
            Word writes = 0, repeated = 0;
            bool simple = true;
            for (auto i = header + 1; i < end; ++i) {
                const auto& ins = program_[i];
                if (ins.opcode_ == LABEL || Stops(ins.opcode_) ||
                    (IsBranch(ins.opcode_) && targets_[i] <= end)) {
                    simple = false;
                    break;
                }
                const Word result = Writes(ins);
                repeated |= writes & result;
                writes |= result;
            }
            if (!simple) {
                continue;
            }
            const Word pinned = repeated | points_[header].live_;
            for (auto i = header + 1; i < end; ++i) {
                const auto ins = program_[i];
                if (!IsPure(ins.opcode_) || (Writes(ins) & pinned) || (Reads(ins) & writes)) {
                    continue;
                }

                /*
                 * Preserve relative order of invariants and every outgoing edge.
                 */
                for (auto j = i; j > header; --j) {
                    program_[j] = program_[j - 1];
                    targets_[j] = targets_[j - 1];
                }
                program_[header++] = ins;
                targets_[end]      = header;
                writes &= ~Writes(ins);
            }
        }
    }

    /**
     * @brief Schedules a node at most once until it is processed.
     * @param index Original instruction position within the validated size limit.
     */
    void Push(std::size_t index) noexcept {
        auto& point = points_[index];
        if (point.pending_ == kIdle) {
            point.pending_ = head_;
            head_          = static_cast<std::uint32_t>(index);
        }
    }

    /**
     * @brief Unlinks the first scheduled instruction.
     * @return Index ready for evaluation, which may be scheduled again.
     */
    [[nodiscard]] std::uint32_t Pop() noexcept {
        const auto index        = head_;
        head_                   = points_[index].pending_;
        points_[index].pending_ = kIdle;
        return index;
    }

    /**
     * @brief Traverses both successors and builds reverse links for reachable branches.
     */
    void Trace() noexcept {
        Push(0);
        while (head_ != kEnd) {
            const auto i        = Pop();
            const auto op       = program_[i].opcode_;
            points_[i].reached_ = true;
            if (IsBranch(op)) {
                const auto target = targets_[i];
                auto&      label  = points_[target];
                points_[i].next_  = label.first_;
                label.first_      = i;
                if (!label.reached_) {
                    Push(target);
                }
            }
            if (!Stops(op) && !points_[i + 1].reached_) {
                Push(i + 1);
            }
        }
    }

    /**
     * @brief Merges the requirements of every reachable successor.
     * @param i Reachable instruction index.
     * @return Live registers immediately following this instruction.
     */
    [[nodiscard]] Word After(std::size_t i) const noexcept {
        const auto op          = program_[i].opcode_;
        const Word fallthrough = Stops(op) ? 0 : points_[i + 1].live_;
        return IsBranch(op) ? fallthrough | points_[targets_[i]].live_ : fallthrough;
    }

    /**
     * @brief Solves live inputs to a fixed point without a recursion or iteration limit.
     */
    void Solve() noexcept {
        /*
         * Process exits first. A pure result only demands its operands once a successor
         * needs the result. Each added bit can reschedule only immediate predecessors.
         */
        for (std::size_t i = 0; i < program_.size(); ++i) {
            if (points_[i].reached_) {
                Push(i);
            }
        }
        while (head_ != kEnd) {
            const auto  i       = Pop();
            const auto& ins     = program_[i];
            const Word  after   = After(i);
            const Word  written = Writes(ins);
            const Word  before  = Discardable(ins.opcode_) && !(written & after)
                                      ? after
                                      : (after & ~written) | Reads(ins);
            auto&       point   = points_[i];
            if (before == point.live_) {
                continue;
            }
            point.live_ = before;
            if (i && points_[i - 1].reached_ && !Stops(program_[i - 1].opcode_)) {
                Push(i - 1);
            }
            for (auto edge = point.first_; edge != kEnd; edge = points_[edge].next_) {
                Push(edge);
            }
        }
    }

    /**
     * @brief Borrowed slots, resolved branch targets and mutable analysis state.
     */
    std::span<Instruction> program_;
    std::size_t*           targets_;
    Point*                 points_;

    /**
     * @brief First pending position or kEnd when the worklist is empty.
     */
    std::uint32_t head_ = kEnd;
};

}

/**
 * @brief Simplifies control flow, then revisits expressions exposed by removed joins.
 * @param program Validated function containing labels.
 * @param targets Original label positions, unchanged until final compaction.
 * @return READY or OUT_OF_MEMORY with the original function unchanged.
 */
Status OptimizeFlow(std::span<Instruction> program, std::size_t* targets) noexcept {
    /*
     * Allocate before rewriting so a failed request never exposes a partial result.
     * Two simplification rounds bound compile time. Each solves liveness to completion.
     */
    std::unique_ptr<Point[]> points(new (std::nothrow) Point[program.size()]);
    if (!points) {
        return Status::OUT_OF_MEMORY;
    }
    PropagateConstants(program, targets);
    XOS_ASM_CHECKPOINT(CONSTANTS, program, targets);
    Simplify(program, Optimization::AGGRESSIVE);
    XOS_ASM_CHECKPOINT(SIMPLIFY, program, targets);
    Flow(program, targets, points.get()).Run();
    for (std::size_t i = 0; i < program.size(); ++i) {
        points[i] = {};
    }
    Simplify(program, Optimization::AGGRESSIVE);
    XOS_ASM_CHECKPOINT(SIMPLIFY, program, targets);
    Flow(program, targets, points.get()).Run(true);
    return Status::READY;
}

}
