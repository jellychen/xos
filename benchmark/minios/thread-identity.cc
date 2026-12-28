/**
 * @file thread-identity.cc
 * @brief System identification, mutable paths and byte order on each native ABI.
 */

#include "user/include/endian.h"
#include "user/include/errno.h"
#include "user/include/libgen.h"
#include "user/include/limits.h"
#include "user/include/pthread.h"
#include "user/include/string.h"
#include "user/include/sys/mman.h"
#include "user/include/sys/utsname.h"
#include "user/include/time.h"
#include "user/include/unistd.h"

namespace {

/**
 * @brief Expected public record, including all unused bytes.
 */
constexpr utsname kExpected{"MiniOS", "minios", "0.1", "MiniOS", MINIOS_MACHINE_NAME};

/**
 * @brief Checks the actual bytes in memory as well as both inverse conversions.
 * @param value Distinct nonzero bytes in increasing order, starting at one.
 * @param big Integer converted for big-endian storage.
 * @param little Integer converted for little-endian storage.
 * @param readBig Decoder for big-endian storage.
 * @param readLittle Decoder for little-endian storage.
 * @return True only if each conversion agrees with the expected wire representation.
 */
template <class Word>
[[nodiscard]] bool ByteOrder(
    Word value,
    Word big,
    Word little,
    Word (*readBig)(Word),
    Word (*readLittle)(Word)) noexcept {
    const auto* forward = reinterpret_cast<const unsigned char*>(&big);
    const auto* reverse = reinterpret_cast<const unsigned char*>(&little);
    for (size_t i = 0; i < sizeof(Word); ++i) {
        if (forward[i] != i + 1 || reverse[i] != sizeof(Word) - i) {
            return false;
        }
    }
    return readBig(big) == value && readLittle(little) == value;
}

/**
 * @brief Requires independent, writable path inputs for the two component functions.
 * @param path Source string copied afresh for each operation.
 * @param name Expected final component.
 * @param parent Expected lexical parent directory.
 */
void Components(const char* path, const char* name, const char* parent) noexcept {
    char first[48];
    char second[48];
    if (strlen(path) >= sizeof(first) || strcmp(basename(strcpy(first, path)), name) ||
        strcmp(dirname(strcpy(second, path)), parent)) {
        _exit(151);
    }
}

/**
 * @brief Verifies all field values, node-name terminators and conversions.
 */
void Cycle() noexcept {
    utsname record;
    memset(&record, 0x55, sizeof(record));
    char name[8];
    memset(name, '!', sizeof(name));
    if (uname(&record) || memcmp(&record, &kExpected, sizeof(record)) ||
        gethostname(name, sizeof(name)) || memcmp(name, "minios\0!", sizeof(name))) {
        _exit(152);
    }
    Components("/a//b/c///", "c", "/a//b");
    constexpr uint16_t small  = 0x0102;
    constexpr uint32_t medium = 0x01020304;
    constexpr uint64_t large  = 0x0102030405060708ULL;
    if (!ByteOrder(small, htobe16(small), htole16(small), be16toh, le16toh) ||
        !ByteOrder(medium, htobe32(medium), htole32(medium), be32toh, le32toh) ||
        !ByteOrder(large, htobe64(large), htole64(large), be64toh, le64toh)) {
        _exit(153);
    }
}

/**
 * @brief Tests each truncation boundary and the zero-length no-access case.
 */
void Names() noexcept {
#if MINIOS_MODULE_mqueue
    /*
     * The descriptor and queue limits share one query. A host-name switch
     * must never capture the queue selector by fallthrough.
     */
    if (sysconf(_SC_MQ_OPEN_MAX) != sysconf(_SC_OPEN_MAX)) {
        _exit(167);
    }
#endif
    if (sysconf(_SC_HOST_NAME_MAX) != HOST_NAME_MAX || gethostname(nullptr, 0) ||
        gethostname(nullptr, 1) != -1 || errno != EFAULT || uname(nullptr) != -1 ||
        errno != EFAULT) {
        _exit(154);
    }
    for (size_t capacity = 0; capacity <= 8; ++capacity) {
        char name[9];
        memset(name, '!', sizeof(name));
        const size_t count = capacity < 7 ? capacity : 7;
        if (gethostname(name, capacity) || memcmp(name, "minios", count)) {
            _exit(155);
        }
        for (size_t i = count; i < sizeof(name); ++i) {
            if (name[i] != '!') {
                _exit(156);
            }
        }
    }
}

/**
 * @brief Requires a failed copy into a protected page to leave the writable prefix intact.
 */
void Boundaries() noexcept {
    auto* pages = static_cast<char*>(
        mmap(nullptr, 8192, PROT_READ | PROT_WRITE, MAP_ANONYMOUS | MAP_PRIVATE, -1, 0));
    if (pages == MAP_FAILED) {
        _exit(157);
    }
    auto* boundary = pages + 4096;
    auto* record   = reinterpret_cast<utsname*>(boundary - 23);
    memset(pages, '!', 8192);
    if (mprotect(boundary, 4096, PROT_READ) || uname(record) != -1 || errno != EFAULT ||
        gethostname(boundary - 2, 7) != -1 || errno != EFAULT) {
        _exit(158);
    }
    for (int i = -23; i < static_cast<int>(sizeof(utsname)); ++i) {
        if (boundary[i] != '!') {
            _exit(159);
        }
    }
    if (gethostname(boundary - 7, HOST_NAME_MAX + 1) || memcmp(boundary - 7, "minios", 7) ||
        mprotect(boundary, 4096, PROT_READ | PROT_WRITE) || uname(record) ||
        memcmp(record, &kExpected, sizeof(*record)) || boundary[-24] != '!' ||
        boundary[sizeof(utsname) - 23] != '!' || munmap(pages, 8192)) {
        _exit(160);
    }
}

/**
 * @brief Exercises independent stack buffers while other callers make identical requests.
 * @param token Unique caller-owned address returned to the joining thread.
 * @return The supplied address on success.
 */
void* Worker(void* token) noexcept {
    for (unsigned i = 0; i < 8; ++i) {
        Cycle();
    }
    return token;
}

/**
 * @brief Joins every concurrent caller and verifies its return value.
 */
void Concurrent() noexcept {
    pthread_t threads[3];
    for (auto& thread : threads) {
        if (pthread_create(&thread, nullptr, Worker, &thread)) {
            _exit(161);
        }
    }
    Worker(nullptr);
    for (auto& thread : threads) {
        void* token = nullptr;
        if (pthread_join(thread, &token) || token != &thread) {
            _exit(162);
        }
    }
}

/**
 * @brief Reports mean nanoseconds for 32 complete, checked cycles without serial output.
 */
void Measure() noexcept {
    timespec start{}, stop{};
    if (clock_gettime(CLOCK_MONOTONIC, &start)) {
        _exit(163);
    }
    for (unsigned i = 0; i < 32; ++i) {
        Cycle();
    }
    if (clock_gettime(CLOCK_MONOTONIC, &stop)) {
        _exit(164);
    }
    const auto elapsed = (stop.tv_sec - start.tv_sec) * 1000000000LL + stop.tv_nsec - start.tv_nsec;
    if (elapsed < 32 || elapsed > UINT32_MAX) {
        _exit(165);
    }
    const auto average = static_cast<unsigned>(elapsed) / 32;
    char       text[]  = "identity 00000000\n";
    for (unsigned i = 0; i < 8; ++i) {
        text[9 + i] = "0123456789abcdef"[(average >> (28 - 4 * i)) & 15];
    }
    if (write(1, text, sizeof(text) - 1) != sizeof(text) - 1) {
        _exit(166);
    }
}

}  // namespace

/**
 * @brief Checks path edge cases, guarded writes and concurrent use before timing.
 */
extern "C" [[noreturn]] void _start() noexcept {
    if (strcmp(basename(nullptr), ".") || strcmp(dirname(nullptr), ".")) {
        _exit(150);
    }
    Components("", ".", ".");
    Components("/", "/", "/");
    Components("//", "/", "/");
    Components("////", "/", "/");
    Components("file///", "file", ".");
    Components("//file", "file", "/");
    Components("/a///", "a", "/");
    Components("a/b///c/", "c", "a/b");
    Components(".././..", "..", "../.");
    Components("/a/../b", "b", "/a/..");
    Names();
    Boundaries();
    Concurrent();
    Measure();
    _exit(72);
}
