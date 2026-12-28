/**
 * @file thread-widemem.cc
 * @brief Wide memory positioning, native output and concurrent publication.
 */

#include "thread-timing.h"

#include "user/include/errno.h"
#include "user/include/limits.h"
#include "user/include/locale.h"
#include "user/include/pthread.h"
#include "user/include/sched.h"
#include "user/include/stdio.h"
#include "user/include/stdlib.h"
#include "user/include/string.h"
#include "user/include/wchar.h"

namespace {

/**
 * @brief Separates native wide storage from multibyte conversion into fixed byte storage.
 */
void Native() noexcept {
    wchar_t* data   = nullptr;
    size_t   size   = 0;
    auto*    stream = open_wmemstream(&data, &size);
    char     scratch[13]{};
    if (!stream || fwide(stream, -1) <= 0 || fileno(stream) != -1 || errno != EBADF ||
        setvbuf(stream, scratch, _IOLBF, sizeof(scratch)) ||
        fputws(L"\u4e2d\U0001f600\n", stream) < 0 || ftello(stream) != 3 || fflush(nullptr) ||
        size != 3 || memcmp(data, L"\u4e2d\U0001f600\n", sizeof(wchar_t) * 4)) {
        _exit(144);
    }
    fpos_t saved{};
    if (fgetpos(stream, &saved) || fseek(stream, 0, SEEK_SET) || putwc(L'X', stream) != 'X' ||
        fflush(stream) || size != 1 || data[0] != L'X' || data[1] != 0x1f600 ||
        fsetpos(stream, &saved) || ftell(stream) != 3 || fputwc(0, stream) ||
        putwc(L'Y', stream) != L'Y' || fclose(stream) || size != 5 || data[3] || data[4] != 'Y' ||
        data[5]) {
        _exit(145);
    }
    free(data);

    char* text = nullptr;
    auto* byte = open_memstream(&text, &size);
    if (!byte || fwide(byte, 1) >= 0 || fclose(byte) || !text || *text || size) {
        _exit(146);
    }
    free(text);
}

/**
 * @brief Checks that descriptor-free update streams can establish either orientation.
 */
void Fixed() noexcept {
    char  data[16]{};
    auto* stream = fmemopen(data, sizeof(data), "w+");
    if (!stream || fwide(stream, 0)) {
        _exit(147);
    }
#if MINIOS_MODULE_utf8
    if (!setlocale(LC_CTYPE, "C.UTF-8") || fputwc(0x4e2d, stream) != 0x4e2d ||
        !setlocale(LC_CTYPE, "C") || ftell(stream) != 3 || memcmp(data, "\xe4\xb8\xad", 4) ||
        fseek(stream, 0, SEEK_SET) || fgetwc(stream) != 0x4e2d) {
        _exit(148);
    }
#else
    if (fputwc(0xff, stream) != 255 || ftell(stream) != 1 || data[1] ||
        fseek(stream, 0, SEEK_SET) || fgetwc(stream) != 255) {
        _exit(149);
    }
#endif
    if (getwc(stream) != WEOF || !feof(stream) || ungetwc('Z', stream) != 'Z' ||
        fseek(stream, 0, SEEK_SET) || feof(stream) || getwc(stream) == 'Z' || fclose(stream)) {
        _exit(150);
    }
}

/**
 * @brief Fails before resizing a wide allocation on overflowing offsets.
 */
void Overflow() noexcept {
    wchar_t  sentinel = 's';
    wchar_t* data     = &sentinel;
    size_t   size     = 10;
    if (open_wmemstream(nullptr, &size) || errno != EINVAL || open_wmemstream(&data, nullptr) ||
        errno != EINVAL || data != &sentinel || size != 10) {
        _exit(151);
    }
    auto* stream = open_wmemstream(&data, &size);
    if (!stream || fputws(L"ok", stream) < 0 || fflush(stream) ||
        fseeko(stream, LONG_MAX, SEEK_SET) || fputwc('X', stream) != WEOF || errno != EOVERFLOW ||
        !ferror(stream) || fflush(stream) || size != 2 || memcmp(data, L"ok", sizeof(L"ok"))) {
        _exit(152);
    }
    clearerr(stream);
    if (fseek(stream, 0, SEEK_END) || fputwc('!', stream) != '!' || fclose(stream) || size != 3 ||
        memcmp(data, L"ok!", sizeof(L"ok!"))) {
        _exit(153);
    }
    free(data);
}

/**
 * @brief Writes whole records to a growing shared stream.
 * @param object Shared wide stream.
 * @return The stream upon successful completion.
 */
void* Emit(void* object) noexcept {
    auto*         stream = static_cast<FILE*>(object);
    const auto    marker = static_cast<wchar_t>('a' + pthread_self() % 16);
    const wchar_t row[]  = {marker, marker, 0x4e2d, marker, L'\n', 0};
    for (unsigned i = 0; i < 8; ++i) {
        if (fputws(row, stream) < 0) {
            _exit(154);
        }
        sched_yield();
    }
    return object;
}

/**
 * @brief Validates locked calls while the registry is also publishing buffers.
 */
void Concurrent() noexcept {
    wchar_t*  data   = nullptr;
    size_t    size   = 0;
    auto*     stream = open_wmemstream(&data, &size);
    pthread_t workers[3]{};
    for (auto& worker : workers) {
        if (!stream || pthread_create(&worker, nullptr, Emit, stream)) {
            _exit(155);
        }
    }
    for (auto worker : workers) {
        void* result = nullptr;
        if (fflush(nullptr) || pthread_join(worker, &result) || result != stream) {
            _exit(156);
        }
    }
    if (fclose(stream) || size != 120 || data[size]) {
        _exit(157);
    }
    for (size_t i = 0; i < size; i += 5) {
        if (data[i] != data[i + 1] || data[i] != data[i + 3] || data[i + 2] != 0x4e2d ||
            data[i + 4] != '\n') {
            _exit(158);
        }
    }
    free(data);
}

/**
 * @brief Grows a wide array across a gap, publishes it and transfers ownership.
 */
void Cycle() noexcept {
    wchar_t* data = nullptr;
    size_t   size = 0;
    auto*    file = open_wmemstream(&data, &size);
    if (!file || fputws(L"A\u4e2d", file) < 0 || fseek(file, 32, SEEK_SET) || fflush(file) ||
        size != 2 || data[2] || putwc(0x1f600, file) != 0x1f600 || fclose(file) || size != 33 ||
        data[0] != 'A' || data[1] != 0x4e2d || data[32] != 0x1f600 || data[33]) {
        _exit(159);
    }
    for (size_t i = 2; i < 32; ++i) {
        if (data[i]) {
            _exit(160);
        }
    }
    free(data);
}

}  // namespace

/**
 * @brief Runs with or without an installed UTF-8 codeset.
 */
extern "C" [[noreturn]] void _start() noexcept {
    Native();
    Fixed();
    Overflow();
    Concurrent();
    MeasureCycles("widemem", Cycle);
    _exit(83);
}
