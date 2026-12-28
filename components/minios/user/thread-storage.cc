/**
 * @file thread-storage.cc
 * @brief On-demand storage for compiler-generated accesses to static thread-local data.
 */

#include "user/thread-variable.h"

#include "abi/syscall.h"
#include "user/include/errno.h"
#include "user/include/stdlib.h"
#include "user/include/unistd.h"

namespace {

using XOS::MiniOS::Detail::ThreadVariable;

constexpr size_t kInlineSlots = 8;
constexpr size_t kAlignment   = 64;

/**
 * @brief First-use allocation shared by the index and small objects of one thread.
 */
struct ThreadStorage {
    /**
     * @brief Current index. Expanding it never moves the indexed objects.
     */
    void** objects_;

    /**
     * @brief Available pointer slots, including any empty ordinals.
     */
    size_t capacity_;

    /**
     * @brief First unused byte in the local object area.
     */
    size_t used_;

    /**
     * @brief Initial index, avoiding a separate allocation for small programs.
     */
    void* slots_[kInlineSlots];

    /**
     * @brief Aligned space for the first small variables, private until thread exit.
     */
    alignas(kAlignment) unsigned char bytes_[192];
};

/*
 * A process assigns ordinals once. The ordinary access path only reads an
 * already assigned ordinal and indexes this thread's pointer array.
 */
constinit size_t g_lastSlot{};

/**
 * @brief Returns storage independent of the application's available TSS keys.
 * @return Private table header after the multibyte conversion state.
 */
[[nodiscard]] ThreadStorage*& Storage() noexcept {
    constexpr auto kOffset = XOS::MiniOS::Abi::kThreadStorageOffset;
    static_assert(kOffset % alignof(ThreadStorage*) == 0);
    static_assert(kOffset + sizeof(ThreadStorage*) <= 320);
    return *reinterpret_cast<ThreadStorage**>(reinterpret_cast<uintptr_t>(MiniOSErrno()) + kOffset);
}

/**
 * @brief Allocates storage only for threads that use compiler TLS.
 * @param address Pointer in the thread prefix to publish on success.
 * @return Private storage with a cleared index.
 */
[[nodiscard]] ThreadStorage& Initialize(ThreadStorage*& address) noexcept {
    void* memory{};
    if (posix_memalign(&memory, alignof(ThreadStorage), sizeof(ThreadStorage))) {
        _exit(127);
    }
    auto* storage      = static_cast<ThreadStorage*>(memory);
    storage->capacity_ = kInlineSlots;
    storage->used_     = 0;
    storage->objects_  = storage->slots_;
    __builtin_memset(storage->slots_, 0, sizeof(storage->slots_));
    address = storage;
    return *storage;
}

/**
 * @brief Resolves a stable index while permitting simultaneous first access.
 * @param variable Writable descriptor emitted with the user image.
 * @return Zero-based slot. A losing allocation leaves a harmless unused ordinal.
 */
[[nodiscard]] size_t Index(ThreadVariable& variable) noexcept {
    auto slot = __atomic_load_n(&variable.slot_, __ATOMIC_RELAXED);
    if (!slot) {
        const auto candidate = __atomic_add_fetch(&g_lastSlot, size_t{1}, __ATOMIC_RELAXED);
        if (__atomic_compare_exchange_n(
                &variable.slot_, &slot, candidate, false, __ATOMIC_RELAXED, __ATOMIC_RELAXED)) {
            slot = candidate;
        }
    }
    return slot - 1;
}

/**
 * @brief Adds zeroed slots, preserving all existing object addresses.
 * @param storage Private thread table to grow.
 * @param index Required zero-based slot number.
 * @details The compiler never checks this ABI for failure. Exiting on allocation
 * failure prevents returning null or aliasing another thread's instance.
 */
void Expand(ThreadStorage& storage, size_t index) noexcept {
    constexpr size_t kLimit = SIZE_MAX / sizeof(void*);
    if (index >= kLimit) {
        _exit(127);
    }
    size_t count = storage.capacity_;
    while (count <= index) {
        count = count > kLimit / 2 ? kLimit : count * 2;
    }
    const bool initial = storage.objects_ == storage.slots_;
    auto*      objects =
        static_cast<void**>(realloc(initial ? nullptr : storage.objects_, count * sizeof(void*)));
    if (!objects) {
        _exit(127);
    }
    if (initial) {
        __builtin_memcpy(objects, storage.slots_, sizeof(storage.slots_));
    }
    __builtin_memset(objects + storage.capacity_, 0, (count - storage.capacity_) * sizeof(void*));
    storage.objects_  = objects;
    storage.capacity_ = count;
}

}  // namespace

/**
 * @brief Implements the compiler's emulated TLS address resolver on every native ABI.
 * @param variable Unique descriptor supplied by the compiler.
 * @return Stable private object, valid through the thread's TSS destructor rounds.
 */
extern "C" void* __emutls_get_address(ThreadVariable* variable) noexcept {
    const auto index   = Index(*variable);
    auto&      address = Storage();
    auto&      storage = address ? *address : Initialize(address);
    if (index >= storage.capacity_) {
        Expand(storage, index);
    }
    auto& object = storage.objects_[index];
    if (!object) {
        /*
         * Small values share one allocation, including their padding. Large
         * and more strictly aligned values use the general allocator.
         */
        const size_t alignment =
            variable->alignment_ < sizeof(void*) ? sizeof(void*) : variable->alignment_;
        const auto offset = (storage.used_ + alignment - 1) & ~(alignment - 1);
        if (alignment <= kAlignment && offset <= sizeof(storage.bytes_) &&
            variable->size_ <= sizeof(storage.bytes_) - offset) {
            object        = storage.bytes_ + offset;
            storage.used_ = offset + variable->size_;
        } else if (posix_memalign(&object, alignment, variable->size_)) {
            _exit(127);
        }
        if (variable->initial_) {
            __builtin_memcpy(object, variable->initial_, variable->size_);
        } else {
            __builtin_memset(object, 0, variable->size_);
        }
    }
    return object;
}

/**
 * @brief Releases compiler storage after user destructors and before retiring heap caches.
 */
extern "C" void MiniOSReleaseStaticTls() noexcept {
    auto& storage = Storage();
    if (!storage) {
        return;
    }
    const auto base = reinterpret_cast<uintptr_t>(storage->bytes_);
    for (size_t index = 0; index < storage->capacity_; ++index) {
        auto* object = storage->objects_[index];
        if (object && reinterpret_cast<uintptr_t>(object) - base >= sizeof(storage->bytes_)) {
            free(object);
        }
    }
    if (storage->objects_ != storage->slots_) {
        free(storage->objects_);
    }
    free(storage);
    storage = nullptr;
}
