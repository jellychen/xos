/**
 * @file thread-memoryio.cc
 * @brief Fixed-capacity memory I/O, growable publication and allocation rollback.
 */

#include "thread-timing.h"

#include "user/include/errno.h"
#include "user/include/fcntl.h"
#include "user/include/limits.h"
#include "user/include/pthread.h"
#include "user/include/stdio.h"
#include "user/include/stdlib.h"
#include "user/include/string.h"
#include "user/include/sys/mman.h"

namespace {

/**
 * @brief Tests fixed windows including embedded NUL, append, pushback and capacity failures.
 */
void Fixed() noexcept {
    char  data[9] = "ABCDEFGH";
    char  bytes[9]{};
    auto* file = fmemopen(data, 7, "w+b");
    if (!file || data[0] || data[1] != 'B' || fileno(file) != -1 || errno != EBADF ||
        fwrite("ab\0c", 2, 2, file) != 2 || data[4] || ftell(file) != 4 ||
        fseek(file, 6, SEEK_SET) || fputc('z', file) != 'z' || data[7] != 'H' ||
        fputc('!', file) != EOF || errno != ENOSPC || !ferror(file)) {
        _exit(104);
    }
    rewind(file);
    if (ferror(file) || fread(bytes, 1, 8, file) != 7 || !feof(file) ||
        memcmp(bytes, "ab\0c\0\0z", 7) || ungetc('y', file) != 'y' || ftell(file) != 6 ||
        fseek(file, 8, SEEK_SET) != -1 || errno != EINVAL || fgetc(file) != 'y' ||
        fseek(file, -1, SEEK_END) || fgetc(file) != 'z' || fclose(file)) {
        _exit(105);
    }

    file = fmemopen(data, 7, "ab+");
    if (!file || ftell(file) != 2 || fseek(file, 0, SEEK_SET) || fgetc(file) != 'a' ||
        fseek(file, 0, SEEK_SET) || fputs("xy", file) < 0 || ftell(file) != 4 ||
        memcmp(data, "abxy\0", 5) || fclose(file)) {
        _exit(106);
    }
    file = fmemopen(data, 7, "r+");
    if (!file || fseek(file, -1, SEEK_END) || fgetc(file) != 'z' || fseek(file, 4, SEEK_SET) ||
        fwrite("12345", 2, 2, file) != 1 || !ferror(file) || errno != ENOSPC ||
        memcmp(data, "abxy123H", 8) || fclose(file)) {
        _exit(107);
    }
    file = fmemopen(data, 7, "a");
    if (!file || ftell(file) != 7 || fputc('!', file) != EOF || errno != ENOSPC || fclose(file) ||
        data[7] != 'H') {
        _exit(108);
    }
    file = fmemopen(data, 7, "rb");
    if (!file || fputc('!', file) != EOF || errno != EBADF || !ferror(file) || fclose(file) ||
        memcmp(data, "abxy123H", 8)) {
        _exit(109);
    }
}

/**
 * @brief Exercises owned update storage and buffer publication across global flushes.
 */
void Buffered() noexcept {
    char  scratch[16]{};
    auto* fixed = fmemopen(nullptr, 16, "w+");
    if (!fixed || setvbuf(fixed, scratch, _IOFBF, sizeof(scratch)) || fputs("cat\n", fixed) < 0 ||
        ftell(fixed) != 4 || fseek(fixed, 0, SEEK_SET)) {
        _exit(110);
    }
    char*  line     = nullptr;
    size_t capacity = 0;
    if (getline(&line, &capacity, fixed) != 4 || strcmp(line, "cat\n") || fclose(fixed)) {
        _exit(111);
    }
    free(line);

    char*  result = nullptr;
    size_t size   = 99;
    auto*  file   = open_memstream(&result, &size);
    if (!file || setvbuf(file, scratch, _IOFBF, sizeof(scratch)) || fflush(file) || !result ||
        size || *result || fputs("abcd", file) < 0 || ftell(file) != 4 || fflush(nullptr) ||
        size != 4 || strcmp(result, "abcd") || fseek(file, 1, SEEK_SET) || fflush(file) ||
        size != 1 || result[3] != 'd' || fputc('!', file) != '!' || fflush(file) || size != 2 ||
        fseeko(file, 0, SEEK_END) || ftello(file) != 4 || fclose(file) || size != 4 ||
        strcmp(result, "a!cd")) {
        _exit(112);
    }
    free(result);
}

/**
 * @brief Leaves result ownership and existing contents intact after allocation failures.
 */
void Failures() noexcept {
    char   sentinel = 's';
    char*  result   = &sentinel;
    size_t size     = 7;
    if (fmemopen(nullptr, 7, "r") || errno != EINVAL || fmemopen(&sentinel, 0, "w+") ||
        errno != EINVAL || fmemopen(&sentinel, 1, "w++") || errno != EINVAL || sentinel != 's' ||
        open_memstream(nullptr, &size) || errno != EINVAL || open_memstream(&result, nullptr) ||
        errno != EINVAL || result != &sentinel || size != 7) {
        _exit(113);
    }
#if defined(MINIOS_FOREGROUND_USER)
    MiniOSCollectHeap();
    void*    pages[32]{};
    unsigned count = 0;
    while (count < 32) {
        auto* page =
            mmap(nullptr, 4096, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (page == MAP_FAILED) {
            break;
        }
        pages[count++] = page;
    }
    if (!count || count == 32 || open_memstream(&result, &size) || errno != ENOMEM ||
        result != &sentinel || size != 7 || fmemopen(&sentinel, 1, "w") || errno != ENOMEM ||
        sentinel != 's') {
        _exit(114);
    }
    while (count) {
        if (munmap(pages[--count], 4096)) {
            _exit(115);
        }
    }
#endif
    auto* file = open_memstream(&result, &size);
    if (!file || fputs("ok", file) < 0 || fflush(file) || fseek(file, LONG_MAX, SEEK_SET) ||
        fputc('x', file) != EOF || errno != EOVERFLOW || !ferror(file) ||
        fseek(file, 1, SEEK_CUR) != -1 || errno != EOVERFLOW || fseek(file, -1, SEEK_SET) != -1 ||
        errno != EINVAL) {
        _exit(116);
    }
    clearerr(file);
    /*
     * A gap larger than the machine's addressable user allocation must
     * fail before zero filling. No stale buffer may escape after rollback.
     */
    if (fseek(file, LONG_MAX / 2, SEEK_SET) || fputc('x', file) != EOF || errno != ENOMEM ||
        !ferror(file) || fflush(file) || size != 2 || strcmp(result, "ok")) {
        _exit(142);
    }
    clearerr(file);
    if (fseek(file, 0, SEEK_END) || fputc('!', file) != '!' || fclose(file) || size != 3 ||
        strcmp(result, "ok!")) {
        _exit(117);
    }
    free(result);
}

/**
 * @brief Grows a sparse output, overwrites a byte and checks the published result.
 */
void Cycle() noexcept {
    char*  data = nullptr;
    size_t size = 0;
    auto*  file = open_memstream(&data, &size);
    fpos_t saved{};
    if (!file || fputs("abc", file) < 0 || fgetpos(file, &saved) || fseek(file, 128, SEEK_SET) ||
        fputc('q', file) != 'q' || fsetpos(file, &saved) || fputc('!', file) != '!' ||
        fflush(file) || size != 4 || fseek(file, 0, SEEK_END) || fclose(file) || size != 129 ||
        memcmp(data, "abc!", 4) || data[128] != 'q' || data[129]) {
        _exit(118);
    }
    for (size_t i = 4; i < 128; ++i) {
        if (data[i]) {
            _exit(119);
        }
    }
    free(data);
}

}  // namespace

/**
 * @brief Runs the same memory stream assertions with wide I/O removed.
 */
extern "C" [[noreturn]] void _start() noexcept {
    Fixed();
    Buffered();
    Failures();
    MeasureCycles("memoryio", Cycle);
    _exit(82);
}
