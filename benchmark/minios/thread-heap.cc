/**
 * @file thread-heap.cc
 * @brief Private mappings, cross-thread heap ownership and environment rollback.
 */

#include "user/include/errno.h"
#include "user/include/pthread.h"
#include "user/include/signal.h"
#include "user/include/stdlib.h"
#include "user/include/string.h"
#include "user/include/sys/mman.h"
#include "user/include/sys/wait.h"
#include "user/include/unistd.h"

namespace {

/*
 * Native targets use four KiB pages and the same protection and sharing bits.
 */
constexpr size_t kPage   = 4096;
constexpr int    kAccess = PROT_READ | PROT_WRITE;
constexpr int    kFlags  = MAP_PRIVATE | MAP_ANONYMOUS;

/**
 * @brief Requires a real protection fault in a child while retaining the parent mapping.
 * @param page A protected byte inherited at the same virtual address.
 * @param store Attempt a write when true, otherwise a read.
 */
void ExpectFault(volatile unsigned char* page, bool store) noexcept {
    /*
     * A normal return from the forbidden operation fails the test even if the
     * child's private write would otherwise be invisible to its parent.
     */
    const pid_t child = _Fork();
    if (!child) {
        if (store) {
            *page = 101;
        } else {
            static_cast<void>(*page);
        }
        _exit(90);
    }
    int status = 0;
    if (child < 0 || waitpid(child, &status, 0) != child || !WIFSIGNALED(status) ||
        WTERMSIG(status) != SIGSEGV) {
        _exit(store ? 91 : 92);
    }
}

/**
 * @brief Exercises permission changes, holes and rollback of failed protection requests.
 */
void Mapping() noexcept {
    /*
     * A partial final page must be backed and initially zero.
     */
    auto* bytes = static_cast<unsigned char*>(mmap(nullptr, 2 * kPage + 1, kAccess, kFlags, -1, 0));
    if (bytes == MAP_FAILED || reinterpret_cast<uintptr_t>(bytes) % kPage || bytes[0] ||
        bytes[kPage] || bytes[2 * kPage]) {
        _exit(61);
    }
    bytes[0]         = 42;
    bytes[2 * kPage] = 73;
    if (mprotect(bytes, kPage, PROT_NONE)) {
        _exit(93);
    }
    ExpectFault(bytes, false);
    if (write(STDOUT_FILENO, bytes, 1) != -1 || errno != EFAULT ||
        mprotect(bytes, kPage, PROT_READ) || bytes[0] != 42) {
        _exit(94);
    }
    ExpectFault(bytes, true);
    if (bytes[0] != 42 || mprotect(bytes, kPage, kAccess) || munmap(bytes + 1, 1) != -1 ||
        errno != EINVAL || munmap(bytes + kPage, 1)) {
        _exit(62);
    }

    /*
     * A failed kernel copy into a read-only target must not consume the pipe byte.
     */
    int ends[2]{};
    if (pipe(ends) || write(ends[1], "Z", 1) != 1 || mprotect(bytes, kPage, PROT_READ) ||
        read(ends[0], bytes, 1) != -1 || errno != EFAULT || bytes[0] != 42 ||
        mprotect(bytes, kPage, kAccess) || read(ends[0], bytes, 1) != 1 || bytes[0] != 'Z' ||
        close(ends[0]) || close(ends[1])) {
        _exit(87);
    }

    /*
     * A failed update across the hole must not revoke the writable first page.
     */
    if (mprotect(bytes, 3 * kPage, PROT_NONE) != -1 || errno != ENOMEM) {
        _exit(63);
    }
    bytes[0] = 11;
    if (bytes[2 * kPage] != 73 || munmap(bytes, 3 * kPage) ||
        mmap(nullptr, 0, kAccess, kFlags, -1, 0) != MAP_FAILED || errno != EINVAL) {
        _exit(64);
    }

    /*
     * Returned frames must not leak previous contents when a new mapping reuses the range.
     */
    for (unsigned i = 0; i < 16; ++i) {
        auto* page = static_cast<unsigned char*>(mmap(nullptr, kPage, kAccess, kFlags, -1, 0));
        if (page == MAP_FAILED || page[0] || page[kPage - 1]) {
            _exit(65);
        }
        page[0]         = 91;
        page[kPage - 1] = 17;
        if (munmap(page, kPage)) {
            _exit(66);
        }
    }
}

/**
 * @brief Verifies overflow checks, alignment and retained bytes after failed growth.
 */
void Storage() noexcept {
    /*
     * Use a nonconstant size to exercise runtime overflow handling.
     */
    volatile size_t huge = SIZE_MAX;
    void*           slot = &slot;
    errno                = EBUSY;
    if (posix_memalign(&slot, 3, 15) != EINVAL || slot != &slot || errno != EBUSY ||
        posix_memalign(&slot, kPage, huge) != ENOMEM || slot != &slot || errno != EBUSY ||
        posix_memalign(&slot, kPage, 1031) || reinterpret_cast<uintptr_t>(slot) % kPage ||
        errno != EBUSY) {
        _exit(67);
    }
    free(slot);
    if (errno != EBUSY || calloc(huge, 2) || errno != ENOMEM) {
        _exit(68);
    }

    /*
     * Small and page-backed blocks must both survive reallocation.
     */
    auto* text   = strdup("retained");
    auto* prefix = strndup("mini:os", 4);
    if (!text || !prefix || strcmp(prefix, "mini") || realloc(text, huge) || errno != ENOMEM ||
        strcmp(text, "retained")) {
        _exit(69);
    }
    free(prefix);
    text = static_cast<char*>(realloc(text, 2 * kPage));
    if (!text || strcmp(text, "retained")) {
        _exit(70);
    }
    memset(text, 1, 2 * kPage);
    free(text);

    /*
     * Verify both slab alignment and clearing after reuse.
     */
    auto* aligned = aligned_alloc(128, 256);
    auto* zeros   = static_cast<unsigned char*>(calloc(kPage, 2));
    if (!aligned || reinterpret_cast<uintptr_t>(aligned) % 128 || !zeros) {
        _exit(71);
    }
    for (unsigned i = 0; i < 2 * kPage; ++i) {
        if (zeros[i]) {
            _exit(72);
        }
    }
    free(zeros);
    free(aligned);
    MiniOSCollectHeap();
}

/**
 * @brief Checks owned copies, borrowed assignment storage and independent child mappings.
 */
void Environment() noexcept {
    /*
     * The borrowed assignment must stay live until it is removed.
     */
    char entry[] = "MODE=one";
    if (setenv("BAD=NAME", "x", 1) != -1 || errno != EINVAL || putenv(entry)) {
        _exit(73);
    }
    entry[5] = 'd';
    if (strcmp(getenv("MODE"), "dne") || setenv("MODE", "two", 0) ||
        strcmp(getenv("MODE"), "dne") || setenv("MODE", "parent", 1) ||
        setenv("MODE", getenv("MODE"), 1)) {
        _exit(74);
    }
    entry[5] = 'a';

    /*
     * The child mutates and releases copies of both heap storage and a protected mapping.
     */
    auto* data = static_cast<unsigned char*>(mmap(nullptr, kPage, kAccess, kFlags, -1, 0));
    if (data == MAP_FAILED) {
        _exit(75);
    }
    data[0] = 99;
    if (mprotect(data, kPage, PROT_NONE)) {
        _exit(76);
    }
    const pid_t child = fork();
    if (!child) {
        if (mprotect(data, kPage, kAccess) || data[0] != 99 || setenv("MODE", "child", 1) ||
            strcmp(getenv("MODE"), "child") || clearenv()) {
            _exit(77);
        }
        data[0] = 7;
        _exit(munmap(data, kPage) ? 78 : 0);
    }
    int status = 0;
    if (child < 0 || waitpid(child, &status, 0) != child || status ||
        mprotect(data, kPage, kAccess) || data[0] != 99 || munmap(data, kPage) ||
        strcmp(getenv("MODE"), "parent") || unsetenv("MODE") || getenv("MODE") || clearenv()) {
        _exit(79);
    }
    MiniOSCollectHeap();
}

/**
 * @brief Frees another thread's allocation and exports a new block across thread exit.
 * @param input Main-thread block transferred to this worker.
 * @return Heap string owned by the joining thread.
 */
void* Exchange(void* input) noexcept {
    if (strcmp(static_cast<char*>(input), "from main")) {
        _exit(80);
    }
    free(input);
    return strdup("from worker");
}

/**
 * @brief Repeatedly recycles worker stacks and detached allocator caches.
 */
void Transfers() noexcept {
    for (unsigned round = 0; round < 5; ++round) {
        /*
         * Three workers and their private slab pages fit alongside the main stack.
         */
        pthread_t threads[3]{};
        for (auto& id : threads) {
            char* text = strdup("from main");
            if (!text || pthread_create(&id, nullptr, Exchange, text)) {
                _exit(81);
            }
        }
        for (auto id : threads) {
            void* value = nullptr;
            if (pthread_join(id, &value) || !value ||
                strcmp(static_cast<char*>(value), "from worker")) {
                _exit(82);
            }
            free(value);
        }
    }
    MiniOSCollectHeap();
}

#if defined(MINIOS_FOREGROUND_USER)
/**
 * @brief Exhausts the finite user window and checks unchanged state and subsequent recovery.
 */
void Exhaustion() noexcept {
    /*
     * Keep an owned assignment and an allocated object live through mapping failure.
     */
    if (setenv("KEEP", "original", 1)) {
        _exit(83);
    }
    char*    original = strdup("unchanged");
    void*    pages[32]{};
    unsigned count = 0;
    while (count < 32) {
        void* page = mmap(nullptr, kPage, kAccess, kFlags, -1, 0);
        if (page == MAP_FAILED) {
            break;
        }
        pages[count++] = page;
    }
    if (!original || !count || count == 32 || errno != ENOMEM || realloc(original, 2 * kPage) ||
        errno != ENOMEM || strcmp(original, "unchanged") ||
        setenv(
            "KEEP", "this is a deliberately longer assignment to use a different size class", 1) !=
            -1 ||
        errno != ENOMEM || strcmp(getenv("KEEP"), "original")) {
        _exit(84);
    }
    /*
     * A new binding requires storage even though the process-wide key slot exists.
     */
    pthread_key_t key{};
    errno = EBUSY;
    if (pthread_key_create(&key, nullptr) || pthread_setspecific(key, original) != ENOMEM ||
        pthread_getspecific(key) || errno != EBUSY) {
        _exit(88);
    }
    while (count) {
        if (munmap(pages[--count], kPage)) {
            _exit(85);
        }
    }
    if (pthread_setspecific(key, original) || pthread_getspecific(key) != original ||
        pthread_key_delete(key)) {
        _exit(89);
    }
    free(original);
    if (setenv("KEEP", "recovered", 1) || clearenv()) {
        _exit(86);
    }
    MiniOSCollectHeap();
}
#endif
}  // namespace

/**
 * @brief Emits the marker after all operations and cleanup succeed.
 */
extern "C" [[noreturn]] void _start() noexcept {
    Mapping();
    Storage();
    Environment();
    Transfers();
#if defined(MINIOS_FOREGROUND_USER)
    Exhaustion();
#endif
    _exit(48);
}
