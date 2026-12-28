/**
 * @file memory.cc
 * @brief Promotes private frame words and forwards equivalent ordinary memory accesses.
 */

#include "passes.h"

#include "effects.h"

#include <algorithm>
#include <bit>

namespace XOS::ASM::Detail {
namespace {

using enum Opcode;

/**
 * @brief Describes a single-entry region whose local pointers never escape.
 * @details First inspect every use without changing the source. A single unsupported
 * alias cancels promotion because all LOCAL instructions refer to the same storage.
 */
struct LocalRange {
    /**
     * @brief Lowest addressed word and one-past-last word in the 256-byte local area.
     */
    unsigned first_ = 32;
    unsigned end_   = 0;

    /**
     * @brief Reserve incoming arguments, implicit carry and all original register groups.
     */
    Word occupied_ = 15 | Bit(63);

    /**
     * @brief Finds contiguous spare registers for the complete accessed range.
     * @param program Validated straight-line instructions borrowed for the scan.
     * @return First free slot or 64 when any access cannot be promoted.
     */
    [[nodiscard]] unsigned Inspect(std::span<const Instruction> program) noexcept {
        /*
         * Track pointer definitions until a write kills them. Offsets are
         * meaningful only for registers whose bit is present in pointers.
         */
        Word pointers = 0;
        Word offsets[64];
        for (const auto& ins : program) {
            const auto op    = ins.opcode_;
            const Word reads = Reads(ins), writes = Writes(ins);
            occupied_ |= reads | writes;
            if (reads & pointers) {
                /*
                 * Only an address use is permitted. Storing the address
                 * itself, including in a vector, would expose our frame.
                 */
                const bool vector = op == V_LOAD || op == V_STORE;
                if ((!vector && op != LOAD64 && op != STORE64) || !(pointers & Bit(ins.left_)) ||
                    (op == STORE64 && (pointers & Bit(ins.right_))) ||
                    (op == V_STORE && (pointers & VectorGroup(ins, ins.right_)))) {
                    return 64;
                }
                const Word     start = offsets[ins.left_] + (vector ? 0 : ins.value_);
                const unsigned bytes = vector ? unsigned(ins.value_ & 255) : 8;
                if ((start & 7) || start > 256 - bytes) {
                    return 64;
                }
                first_ = std::min(first_, unsigned(start / 8));
                end_   = std::max(end_, unsigned((start + bytes) / 8));
            }
            pointers &= ~writes;
            if (op == LOCAL) {
                offsets[ins.destination_] = ins.value_;
                pointers |= writes;
            }
        }

        /*
         * A consecutive mapping preserves overlaps between vector groups
         * and individual words. A dead local requires no physical storage.
         */
        if (!end_) {
            return 4;
        }
        const Word mask = Bit(end_ - first_) - 1;
        for (unsigned i = 4; i + end_ - first_ <= 63; ++i) {
            if (!(occupied_ & (mask << i))) {
                return i;
            }
        }
        return 64;
    }
};

/**
 * @brief Maps ordinary scalar loads to their exact extension after a matching store.
 * @param op Scalar or vector load candidate.
 * @return Replacement opcode, or NOP when the instruction is not an ordinary load.
 */
[[nodiscard]] constexpr Opcode Extension(Opcode op) noexcept {
    switch (op) {
    case LOAD8:    return ZEXT8;
    case LOAD_S8:  return SEXT8;
    case LOAD16:   return ZEXT16;
    case LOAD_S16: return SEXT16;
    case LOAD32:   return ZEXT32;
    case LOAD_S32: return SEXT32;
    case LOAD64:   return MOVE;
    case V_LOAD:   return V_COPY;
    default:       return NOP;
    }
}

/**
 * @brief Tests whether the store and load address the same number of bytes.
 * @param store Ordinary store instruction.
 * @param load Ordinary load instruction with the same base register.
 * @return True for a complete store-to-load match, including the byte displacement.
 */
[[nodiscard]] bool Covers(const Instruction& store, const Instruction& load) noexcept {
    const auto op = load.opcode_;
    if (store.opcode_ == V_STORE) {
        return op == V_LOAD && (store.value_ & 255) == (load.value_ & 255);
    }
    if (store.value_ != load.value_) {
        return false;
    }
    switch (store.opcode_) {
    case STORE8:  return op == LOAD8 || op == LOAD_S8;
    case STORE16: return op == LOAD16 || op == LOAD_S16;
    case STORE32: return op == LOAD32 || op == LOAD_S32;
    case STORE64: return op == LOAD64;
    default:      return false;
    }
}

}

/**
 * @brief Replaces nonescaping local storage with initially zero virtual registers.
 * @param program Mutable straight-line region with no external entry points.
 */
void PromoteLocals(std::span<Instruction> program) noexcept {
    if (std::none_of(
            program.begin(), program.end(), [](const auto& ins) { return ins.opcode_ == LOCAL; })) {
        return;
    }
    LocalRange     range;
    const unsigned base = range.Inspect(program);
    if (base == 64) {
        return;
    }

    /*
     * Replay the proven pointer lifetimes. Reuse original writes for
     * invalidation, even after a local load becomes a register move.
     */
    Word pointers = 0;
    Word offsets[64];
    for (auto& ins : program) {
        const Word written = Writes(ins);
        if (ins.opcode_ == LOCAL) {
            offsets[ins.destination_] = ins.value_;
            pointers |= written;
            ins = {};
            continue;
        }
        if (Reads(ins) & pointers) {
            const bool vector = ins.opcode_ == V_LOAD || ins.opcode_ == V_STORE;
            const bool store  = ins.opcode_ == STORE64 || ins.opcode_ == V_STORE;
            const Word offset = offsets[ins.left_] + (vector ? 0 : ins.value_);
            const auto slot   = static_cast<std::uint8_t>(base + offset / 8 - range.first_);
            ins               = {
                vector ? V_COPY : MOVE,
                store ? slot : ins.destination_,
                store ? ins.right_ : slot,
                0,
                vector ? ins.value_ : 0};
        }
        pointers &= ~written;
    }
}

/**
 * @brief Eliminates repeated ordinary loads and forwards values from a matching store.
 * @param prior Earlier instructions within the function, borrowed during this lookup.
 * @param ins Current validated instruction rewritten in place when safe.
 */
void ForwardLoad(std::span<const Instruction> prior, Instruction& ins) noexcept {
    const auto extension = Extension(ins.opcode_);
    if (extension == NOP) {
        return;
    }

    /*
     * Every store may alias, even when its base register is different.
     * Stop at the first one. Calls and synchronization are memory barriers.
     * A bounded search prevents quadratic compile time for long functions.
     */
    constexpr std::size_t kWindow = 16;
    Word                  changed = 0;
    for (std::size_t i = 0; i < kWindow && i < prior.size(); ++i) {
        const auto& prev = prior[prior.size() - i - 1];
        const auto  op   = prev.opcode_;
        if (op == LABEL || IsBranch(op) || Stops(op) || op == CALL ||
            (op >= FENCE && op <= ATOMIC_CAS64) || (Writes(prev) & Bit(ins.left_))) {
            return;
        }
        const bool store =
            op == STORE8 || op == STORE16 || op == STORE32 || op == STORE64 || op == V_STORE;
        if (store || (op == ins.opcode_ && prev.value_ == ins.value_ && prev.left_ == ins.left_)) {
            if (prev.left_ != ins.left_ || (store && !Covers(prev, ins))) {
                return;
            }

            /*
             * Preserve all source words and the original truncation. A
             * preceding load has already performed any required extension.
             */
            const auto source = store ? prev.right_ : prev.destination_;
            const bool vector = ins.opcode_ == V_LOAD;
            const Word group  = vector ? VectorGroup(ins, source) : Bit(source);
            if (!(changed & group)) {
                ins = {
                    store || vector ? extension : MOVE,
                    ins.destination_,
                    source,
                    0,
                    vector ? ins.value_ : 0};
            }
            return;
        }
        changed |= Writes(prev);
    }
}

}
