/**
 * @file stream-model.cc
 * @brief Compares memory stream storage with a fixed reference array after each operation.
 */

#include "user/include/stdlib.h"
#include "user/include/string.h"
#include "user/include/wchar.h"
#include "user/memstream.h"

#undef realloc
extern "C" void* realloc(void* pointer, size_t size) noexcept;

namespace {

/**
 * @brief Consecutive resize requests to reject in this single-threaded test.
 */
unsigned g_resizeFailures{};

}  // namespace

/**
 * @brief Injects failures into the geometric and exact-size allocation attempts.
 * @param pointer Original storage.
 * @param size Requested size in bytes.
 * @return New storage or null, preserving the old allocation on failure.
 */
extern "C" void* MiniOSStreamResize(void* pointer, size_t size) noexcept {
    if (g_resizeFailures) {
        --g_resizeFailures;
        return nullptr;
    }
    return realloc(pointer, size);
}

/**
 * @brief Supplies the host test with private error storage.
 * @return Address used by the native errno macro.
 */
extern "C" int* MiniOSErrno() noexcept {
    static int error{};
    return &error;
}

/**
 * @brief Bypasses the registry for storage tests. Guest tests cover locking and close.
 * @return The handle initialized by the native open routine.
 */
FILE* XOS::MiniOS::Detail::MemoryStream::Attach() noexcept {
    return &file_;
}

namespace {

/**
 * @brief Generates a reproducible operation or operand from a sequence seed.
 * @param seed Current generator state.
 * @return Upper bits from the next state.
 */
unsigned Next(unsigned& seed) noexcept {
    seed = seed * 1664525u + 1013904223u;
    return seed >> 8;
}

/**
 * @brief Checks a mixed sequence of writes, invalid seeks, valid seeks and publications.
 * @tparam Unit Byte or native wide character.
 * @param seed Starting state of the operation generator.
 * @return True when the cursor, length, terminator and published prefix always agree.
 */
template <typename Unit>
bool Sequence(unsigned seed) noexcept {
    /*
     * The public open call owns the allocation until Publish reports it.
     * A flat reference array never reallocates and starts with zero-filled gaps.
     */
    Unit*  output{};
    size_t published{};
    FILE*  file;
    if constexpr (sizeof(Unit) == 1) {
        file = open_memstream(&output, &published);
    } else {
        file = open_wmemstream(&output, &published);
    }
    if (!file) {
        return false;
    }

    auto& memory = *file->memory_;
    Unit  expected[257]{};
    off_t position{};
    off_t end{};
    file->writing_ = true;
    for (unsigned step = 0; step < 256; ++step) {
        const auto action = Next(seed) % 8;
        if (action == 0) {
            if (memory.Seek(-position - 1, SEEK_CUR) != -1 || errno != EINVAL) {
                return false;
            }
        } else if (action <= 3 || position > 240) {
            const off_t next   = Next(seed) % 241;
            const auto  origin = action == 1 ? SEEK_SET : action == 2 ? SEEK_CUR : SEEK_END;
            const off_t base   = action == 1 ? 0 : action == 2 ? position : end;
            if (memory.Seek(next - base, origin)) {
                return false;
            }
            position = next;
        } else {
            Unit         source[16]{};
            const size_t count = 1 + Next(seed) % 16;
            for (size_t i = 0; i < count; ++i) {
                const auto value = Next(seed);
                source[i] =
                    value % 7 ? static_cast<Unit>(value % (sizeof(Unit) == 1 ? 128 : 55296)) : 0;
                expected[position++] = source[i];
            }
            const auto bytes = count * sizeof(Unit);
            if (memory.Write(reinterpret_cast<const char*>(source), bytes) != bytes) {
                return false;
            }
            if (position > end) {
                end = position;
            }
        }
        memory.Publish();
        const auto prefix = static_cast<size_t>(position < end ? position : end);
        if (memory.Position() != position || published != prefix || !output ||
            memcmp(output, expected, prefix * sizeof(Unit)) || (position >= end && output[end])) {
            return false;
        }
    }
    free(output);
    free(file);
    return true;
}

/**
 * @brief Rejects the larger resize alone, then both attempts before retrying.
 * @return True when failure preserves the previous publication, cursor and contents.
 */
bool Resize() noexcept {
    char*  output{};
    size_t length{};
    auto*  file = open_memstream(&output, &length);
    if (!file) {
        return false;
    }
    auto& memory = *file->memory_;
    if (memory.Write("abcd", 4) != 4) {
        return false;
    }
    g_resizeFailures = 1;
    if (memory.Write("e", 1) != 1 || g_resizeFailures) {
        return false;
    }
    memory.Publish();
    char* previous   = output;
    g_resizeFailures = 2;
    if (memory.Write("f", 1) || g_resizeFailures || errno != ENOMEM || memory.Position() != 5) {
        return false;
    }
    memory.Publish();
    if (output != previous || length != 5 || memcmp(output, "abcde", 6) ||
        memory.Write("f", 1) != 1) {
        return false;
    }
    memory.Publish();
    const bool recovered = length == 6 && !memcmp(output, "abcdef", 7);
    free(output);
    free(file);
    return recovered;
}

}  // namespace

/**
 * @brief Exercises both storage widths and deterministic allocation failures.
 * @return Zero when the backend matches the reference and recovers from failure.
 */
int main() {
    if (!Resize()) {
        return 1;
    }
    for (unsigned seed = 1; seed <= 128; ++seed) {
        if (!Sequence<char>(seed) || !Sequence<wchar_t>(seed)) {
            printf("memory stream mismatch at seed %u\n", seed);
            return 2;
        }
    }
    printf("memory streams: 65536 operations and resize rollback PASS\n");
    return 0;
}
