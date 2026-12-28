/**
 * @file compiler.cc
 * @brief Validates control flow and register ranges before native or portable execution.
 */

#include "compiler.h"

#include "operation.h"
#include "opt/checkpoint.h"
#include "opt/effects.h"
#include "opt/frame.h"
#include "opt/storage.h"
#include "validation.h"
#include "platform.h"

#include "arch/function.h"

#include <algorithm>
#include <memory>
#include <new>
#include <utility>

namespace XOS::ASM {
namespace {

/**
 * @brief Maximum instruction count keeps both native branch formats in range.
 */
constexpr std::size_t kLimit = 1u << 20;

/**
 * @brief Checks register group ends, lane widths and indexed lane accesses.
 * @param ins Vector instruction with an encoded layout.
 * @return True if every read and write stays inside the register bank.
 */
bool ValidVector(const Instruction& ins) noexcept {
    /*
     * Distinguish scalar, vector and address operands before checking their extent.
     */
    const auto op    = ins.opcode_;
    const auto size  = ins.value_ & 255;
    const auto width = (ins.value_ >> 8) & 255;
    const auto lane  = ins.value_ >> 16;
    if ((size != 8 && size != 16 && size != 32 && size != 64) ||
        (width != 1 && width != 2 && width != 4 && width != 8) || lane >= size / width ||
        ((op == Opcode::V_EXTEND || op == Opcode::V_EXTEND_SIGNED) && width == 8) ||
        (op >= Opcode::V_FADD && width < 4)) {
        return false;
    }
    const auto last = 64 - size / 8;
    if (op != Opcode::V_EXTRACT && op != Opcode::V_EXTRACT_SIGNED && op != Opcode::V_SIGN &&
        op != Opcode::V_STORE && ins.destination_ > last) {
        return false;
    }
    if (op != Opcode::V_LOAD && op != Opcode::V_STORE && op != Opcode::V_SPLAT &&
        ins.left_ > last) {
        return false;
    }
    const bool vectorRight = op == Opcode::V_STORE || op == Opcode::V_SHUFFLE ||
                             (op >= Opcode::V_ADD && op <= Opcode::V_XOR) || op >= Opcode::V_FADD;
    return !vectorRight || ins.right_ <= last;
}

}

/**
 * @brief Resolves forward and backward branches before any side effects are allowed.
 * @param program Borrowed function.
 * @param targets Receives per-instruction branch destinations on success.
 * @return READY for a well-formed program or a failure status.
 */
Status Detail::ValidateProgram(
    std::span<const Instruction>    program,
    std::unique_ptr<std::size_t[]>& targets) noexcept {
    if (program.empty() || program.size() > kLimit ||
        (program.back().opcode_ != Opcode::RETURN && program.back().opcode_ != Opcode::TAIL_CALL)) {
        return Status::INVALID_ARGUMENT;
    }

    /*
     * Sort label identifiers once so sparse labels never determine allocation size.
     */
    using Label       = std::pair<Word, std::size_t>;
    std::size_t count = 0;
    bool        jumps = false;
    for (const auto& ins : program) {
        const auto op = ins.opcode_;
        if (op > Opcode::V_FDIV || ins.destination_ >= 64 || ins.left_ >= 64 || ins.right_ >= 64 ||
            ((op == Opcode::CALL || op == Opcode::TAIL_CALL) && ins.left_ > 60) ||
            (op == Opcode::PREFETCH && ins.value_ > 3) ||
            (op == Opcode::LOCAL && ins.value_ >= 256) ||
            (op >= Opcode::V_COPY && !ValidVector(ins))) {
            return Status::INVALID_ARGUMENT;
        }
        jumps |= Detail::IsBranch(op);
        if (op == Opcode::LABEL) {
            ++count;
        }
    }

    /*
     * Straight-line expressions need neither a symbol table nor target storage.
     */
    if (!count) {
        return jumps ? Status::INVALID_ARGUMENT : Status::READY;
    }

    /*
     * Keep the numeric targets separate from the borrowed source for repeatable compilation.
     */
    std::unique_ptr<Label[]> labels(new (std::nothrow) Label[count + 1]);
    targets.reset(new (std::nothrow) std::size_t[program.size()]{});
    if (!labels || !targets) {
        return Status::OUT_OF_MEMORY;
    }
    count = 0;
    for (std::size_t i = 0; i < program.size(); ++i) {
        if (program[i].opcode_ == Opcode::LABEL) {
            labels[count++] = {program[i].value_, i};
        }
    }
    std::sort(labels.get(), labels.get() + count);
    for (std::size_t i = 1; i < count; ++i) {
        if (labels[i - 1].first == labels[i].first) {
            return Status::INVALID_ARGUMENT;
        }
    }
    for (std::size_t i = 0; i < program.size(); ++i) {
        if (!Detail::IsBranch(program[i].opcode_)) {
            continue;
        }

        /*
         * The instruction index is the secondary key. Search from zero to find the label.
         */
        const auto id    = program[i].value_;
        const auto match = std::lower_bound(labels.get(), labels.get() + count, Label{id, 0});
        if (match == labels.get() + count || match->first != id) {
            return Status::INVALID_ARGUMENT;
        }
        targets[i] = match->second;
    }
    return Status::READY;
}

/**
 * @brief Emits a complete function in two passes and transfers it to executable pages.
 * @param program Trusted source valid for both passes.
 * @param level Optimization policy applied after validating all original instructions.
 * @return Immutable code or a non-callable error owner.
 */
Code CompileFunction(std::span<const Instruction> program, Optimization level) noexcept {
    /*
     * Never allow a failed allocation or unsupported backend to publish partial code.
     */
    Code                           failure;
    std::unique_ptr<std::size_t[]> targets;
    Detail::Storage                storageForPasses;
    const auto                     status = storageForPasses.Prepare(program, targets, level);
    if (status != Status::READY) {
        failure.status_ = status;
        return failure;
    }
#if defined(XOS_ASM_LEAF)
    /*
     * A short expression can be emitted directly into stack scratch space. Fall back
     * before publication if control flow, register pressure or size requires a frame.
     */
    std::uint8_t   temporary[512];
    Detail::Buffer leaf{temporary, sizeof(temporary)};
    const bool     emitted = Detail::Leaf(leaf, program, targets.get());
    if (emitted && leaf.size_ <= sizeof(temporary)) {
        return Platform::Allocate({temporary, leaf.size_});
    }
#endif
#if defined(XOS_ASM_NATIVE_FUNCTION)
    /*
     * Branch formats have fixed lengths, so placeholder distances suffice during layout.
     */
    failure.status_ = Status::OUT_OF_MEMORY;
    std::unique_ptr<std::size_t[]> offsets(new (std::nothrow) std::size_t[program.size()]);
    if (!offsets) {
        return failure;
    }
    Detail::Buffer layout;
    Detail::AnalyzeFrame(layout, program, level);
    Detail::Enter(layout);
    for (std::size_t i = 0; i < program.size(); ++i) {
        offsets[i] = layout.size_;
        Detail::Emit(layout, program[i], 0);
    }
    if (layout.size_ >= (1u << 27)) {
        return {};
    }

    /*
     * Emit only into private scratch bytes. No branch fixups are made after sealing.
     */
    std::unique_ptr<std::uint8_t[]> storage(new (std::nothrow) std::uint8_t[layout.size_]);
    if (!storage) {
        return failure;
    }
    Detail::Buffer out{storage.get(), layout.size_};
    out.used_   = layout.used_;
    out.locals_ = layout.locals_;
    Detail::Enter(out);
    for (std::size_t i = 0; i < program.size(); ++i) {
        if (offsets[i] != out.size_) {
            return {};
        }
        Detail::Emit(out, program[i], targets ? offsets[targets[i]] : 0);
    }
    if (!out.valid_ || out.size_ != layout.size_) {
        return {};
    }
    return Platform::Allocate({storage.get(), out.size_});
#else
    return {};
#endif
}

/**
 * @brief Borrows a literal program until its native copy is sealed.
 * @param program Complete instruction list.
 * @param level Policy forwarded to the span overload.
 * @return Independent owner of the machine code.
 */
Code CompileFunction(std::initializer_list<Instruction> program, Optimization level) noexcept {
    return CompileFunction(std::span<const Instruction>(program), level);
}

/**
 * @brief Executes a validated program without native code generation.
 * @param program Borrowed trusted instruction stream.
 * @param arguments Up to four argument words.
 * @param result Receives the returned word.
 * @return Execution or validation status.
 */
Status Evaluate(
    std::span<const Instruction> program,
    std::span<const Word>        arguments,
    Word&                        result) noexcept {
    if (arguments.size() > 4) {
        return Status::INVALID_ARGUMENT;
    }

    /*
     * The last 32 words implement the same zeroed local region as the native frame.
     */
    std::unique_ptr<std::size_t[]> targets;
    const auto                     status = Detail::ValidateProgram(program, targets);
    if (status != Status::READY) {
        return status;
    }
    alignas(16) Word frame[96]{};
    std::copy(arguments.begin(), arguments.end(), frame);
    std::size_t pc = 0;
    while (pc < program.size()) {
        /*
         * All jumps refer to labels resolved before execution.
         */
        const auto& ins  = program[pc];
        const auto  left = ins.left_;
#if defined(XOS_ASM_VERIFY_PASSES)
        /*
         * Coverage counts actual visits, including back edges. Only a
         * test-installed probe may impose a budget on interpreter execution.
         */
        if (auto* probe = Detail::probe) {
            if (!probe->remaining_) {
                return Status::INVALID_ARGUMENT;
            }
            --probe->remaining_;
            if (probe->counts_) {
                ++probe->counts_[static_cast<unsigned>(ins.opcode_)];
            }
        }
#endif
        switch (ins.opcode_) {
        case Opcode::RETURN: result = frame[left]; return Status::READY;
        case Opcode::TAIL_CALL:
            result = reinterpret_cast<NativeFunction*>(frame[ins.right_])(
                frame[left], frame[left + 1], frame[left + 2], frame[left + 3]);
            return Status::READY;
        case Opcode::JUMP: pc = targets[pc]; continue;
        case Opcode::JUMP_ZERO:
        case Opcode::JUMP_NONZERO:
            if ((frame[left] == 0) == (ins.opcode_ == Opcode::JUMP_ZERO)) {
                pc = targets[pc];
                continue;
            }
            break;
        case Opcode::LABEL:
        case Opcode::NOP:   break;
        default:            Detail::Resolve(ins.opcode_)(frame, Detail::Pack(ins), ins.value_); break;
        }
        ++pc;
    }
    return Status::INVALID_ARGUMENT;
}

}
