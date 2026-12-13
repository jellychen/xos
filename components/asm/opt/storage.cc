/**
 * @file storage.cc
 * @brief Prepares validated private rewrites and caller-owned inspection buffers.
 */

#include "storage.h"

#include "../validation.h"
#include "optimizer.h"
#include "passes.h"

#include <algorithm>
#include <new>

namespace XOS::ASM {

/**
 * @brief Checks the original program and returns only its valid optimized prefix.
 * @param program Borrowed mutable storage.
 * @param level Requested optimization policy.
 * @return Rewritten view or an empty span on failure.
 */
std::span<Instruction> OptimizeInPlace(
    std::span<Instruction> program,
    Optimization           level) noexcept {
    std::unique_ptr<std::size_t[]> targets;
    if (level > Optimization::AGGRESSIVE ||
        Detail::ValidateProgram(program, targets) != Status::READY) {
        return {};
    }
    if (level != Optimization::NONE &&
        Detail::OptimizeValidated(program, targets.get(), level) != Status::READY) {
        return {};
    }
    return program;
}

/**
 * @brief Defers storage construction until validation succeeds and optimization is enabled.
 * @param program Original view to replace only after a successful rewrite.
 * @param targets Resolved indices updated during compaction.
 * @param level Policy for this function only.
 * @return Validation or optimization status.
 */
Status Detail::Storage::Prepare(
    std::span<const Instruction>&   program,
    std::unique_ptr<std::size_t[]>& targets,
    Optimization                    level) noexcept {
    if (level > Optimization::AGGRESSIVE) {
        return Status::INVALID_ARGUMENT;
    }
    const auto status = ValidateProgram(program, targets);
    if (status != Status::READY || level == Optimization::NONE) {
        return status;
    }

    /*
     * The source can be shared by concurrent compilers, including different policies.
     */
    Instruction* data = nullptr;
    if (program.size() <= inline_capacity_) {
        data = local_.emplace().data();
    } else {
        heap_.reset(new (std::nothrow) Instruction[program.size()]);
        data = heap_.get();
        if (!data) {
            return Status::OUT_OF_MEMORY;
        }
    }
    std::copy(program.begin(), program.end(), data);
    std::span<Instruction> rewritten(data, program.size());
    const auto             result = OptimizeValidated(rewritten, targets.get(), level);
    if (result == Status::READY) {
        program = rewritten;
    }
    return result;
}

}
