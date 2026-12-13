/**
 * @file startup-stack.cc
 * @brief compatible AArch64 process input stack and auxiliary vector.
 */

#include "compat/aarch64/startup-stack.h"

#include "abi/syscall.h"
#include "drivers/virtio-rng.h"

namespace XOS::MiniOS::Detail {

namespace {

/**
 * @brief Copies the strings and appends pointers in their original vector order.
 * @param space Inactive user address space.
 * @param top Downward-moving string cursor.
 * @param output Destination pointer vector in kernel memory.
 * @param strings Copied kernel strings.
 * @param count Number of string entries.
 * @return True after publishing the terminated pointer vector.
 */
bool CopyStrings(
    AddressSpace& space,
    uintptr_t&    top,
    uintptr_t*&   output,
    const char (&strings)[kStartupStrings][kStartupBytes],
    unsigned count) noexcept {
    for (unsigned index = 0; index < count; ++index) {
        size_t bytes = 1;
        while (strings[index][bytes - 1] != '\0') {
            ++bytes;
        }
        top -= bytes;
        if (!space.Write(top, strings[index], bytes)) {
            return false;
        }
        *output++ = top;
    }
    *output++ = 0;
    return true;
}

/**
 * @brief Appends an aux vector tag and value.
 * @param output In/out kernel buffer cursor.
 * @param type compatibility ELF auxiliary tag.
 * @param value Associated machine-word value.
 */
void Append(uintptr_t*& output, uintptr_t type, uintptr_t value) noexcept {
    *output++ = type;
    *output++ = value;
}

}  // namespace

/**
 * @brief Encodes the compatibility initial stack with a 16-byte aligned SP and zeroed registers.
 * @param space Destination for startup words and strings.
 * @param frame Frame receiving the entry and stack pointer.
 * @param top Top of the mapped initial stack.
 * @param image Validated static executable metadata.
 * @param startup Copied argument and environment vectors.
 * @return Zero or a negative ABI error.
 */
int BuildCompatStack(
    AddressSpace&   space,
    UserContext&    frame,
    uintptr_t       top,
    const ElfImage& image,
    const Startup&  startup) noexcept {
    using namespace Abi;

    /*
     * Musl reads PT_TLS from the mapped ELF program table before it can call main.
     */
    if (image.phdr_ == 0) {
        return -kExecFormat;
    }

    /*
     * argc, two terminated string vectors, then the terminated list of auxv pairs.
     */
    uintptr_t  words[1 + 2 * (kStartupStrings + 1) + 2 * 13]{};
    uintptr_t* output = words;
    *output++         = startup.arguments_count_;
    if (!CopyStrings(space, top, output, startup.arguments_, startup.arguments_count_) ||
        !CopyStrings(space, top, output, startup.environment_, startup.environment_count_)) {
        return -kArgsTooBig;
    }

    Append(output, 3, image.phdr_);   // AT_PHDR
    Append(output, 4, 56);            // AT_PHENT
    Append(output, 5, image.phnum_);  // AT_PHNUM
    Append(output, 6, kUserPage);     // AT_PAGESZ
    Append(output, 9, image.entry_);  // AT_ENTRY
    Append(output, 11, 0);            // AT_UID
    Append(output, 12, 0);            // AT_EUID
    Append(output, 13, 0);            // AT_GID
    Append(output, 14, 0);            // AT_EGID
    Append(output, 16, 3);            // AT_HWCAP: FP and Advanced SIMD
    Append(output, 23, 0);            // AT_SECURE
    uint8_t random[16];
    if (ReadEntropy(random, sizeof(random), true) == static_cast<int>(sizeof(random))) {
        top -= sizeof(random);
        if (!space.Write(top, random, sizeof(random))) {
            return -kArgsTooBig;
        }
        Append(output, 25, top);  // AT_RANDOM
    }
    Append(output, 0, 0);  // AT_NULL

    const size_t    bytes = (output - words) * sizeof(uintptr_t);
    const uintptr_t stack = (top - bytes) & ~static_cast<uintptr_t>(15);
    if (!space.Write(stack, words, bytes)) {
        return -kArgsTooBig;
    }
    frame        = {};
    frame.stack_ = stack;
    frame.pc_    = image.entry_;
    return 0;
}

}  // namespace XOS::MiniOS::Detail
