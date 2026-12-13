/**
 * @file pthread-local.cc
 * @brief Generation-tagged pthread keys.
 */

#include "user/thread-binding.h"
#include "user/include/pthread.h"

#include "abi/syscall.h"
#include "user/include/errno.h"
#include "user/include/stdlib.h"

namespace {

using Destructor                   = void (*)(void*);
constexpr uintptr_t kReserved      = UINTPTR_MAX;
constexpr uintptr_t kMaxGeneration = sizeof(uintptr_t) == sizeof(pthread_key_t)
                                         ? static_cast<uintptr_t>(UINT64_MAX / PTHREAD_KEYS_MAX)
                                         : kReserved - 2;

/**
 * @brief Even states are free, odd states identify a live generation.
 */
struct Slot {
    /**
     * @brief Native-width atomic generation or the temporary reservation marker.
     */
    uintptr_t state_;

    /**
     * @brief Callback published before the corresponding generation becomes live.
     */
    Destructor destroy_;
};

constinit Slot g_slots[PTHREAD_KEYS_MAX]{};

using XOS::MiniOS::User::Detail::Binding;

/**
 * @brief Only a thread with non-null associations allocates binding nodes.
 * @return Mutable head of the current thread's binding list.
 */
Binding*& Bindings() noexcept {
    constexpr auto offset = XOS::MiniOS::Abi::kCleanupHeadOffset + sizeof(void*);
    return *reinterpret_cast<Binding**>(reinterpret_cast<uintptr_t>(MiniOSErrno()) + offset);
}

/**
 * @brief Matches both the slot index and its published generation.
 * @param key Opaque user key whose generation must fit a native word.
 * @return True only for a live key.
 */
bool Live(pthread_key_t key) noexcept {
    const auto state = key / PTHREAD_KEYS_MAX;
    return (state & 1) && state < kReserved &&
           __atomic_load_n(&g_slots[key % PTHREAD_KEYS_MAX].state_, __ATOMIC_ACQUIRE) == state;
}

/**
 * @brief Clears the association before entering a destructor that may bind again.
 * @param key Identity recorded at assignment time.
 * @param value Current thread's stored pointer.
 * @return True if a destructor ran.
 */
bool Release(pthread_key_t key, void*& value) noexcept {
    if (!value || !Live(key)) {
        return false;
    }
    const auto destroy =
        __atomic_load_n(&g_slots[key % PTHREAD_KEYS_MAX].destroy_, __ATOMIC_ACQUIRE);
    if (!destroy || !Live(key)) {
        return false;
    }
    auto* argument = value;
    value          = nullptr;
    destroy(argument);
    return true;
}

}  // namespace

/**
 * @brief Reserves a free slot and publishes its destructor before returning the key.
 * @param key Output left unchanged on failure.
 * @param destroy Optional callback for non-null values at thread exit.
 * @return Zero on success, EAGAIN on exhaustion or EINVAL for null output.
 */
extern "C" int pthread_key_create(pthread_key_t* key, Destructor destroy) noexcept {
    if (!key) {
        return EINVAL;
    }
    for (unsigned i = 0; i < PTHREAD_KEYS_MAX; ++i) {
        auto& slot  = g_slots[i];
        auto  state = __atomic_load_n(&slot.state_, __ATOMIC_RELAXED);
        if ((state & 1) || state >= kMaxGeneration ||
            !__atomic_compare_exchange_n(
                &slot.state_, &state, kReserved, false, __ATOMIC_ACQ_REL, __ATOMIC_RELAXED)) {
            continue;
        }

        const auto generation = state + 1;
        __atomic_store_n(&slot.destroy_, destroy, __ATOMIC_RELEASE);
        __atomic_store_n(&slot.state_, generation, __ATOMIC_RELEASE);
        *key = static_cast<pthread_key_t>(generation) * PTHREAD_KEYS_MAX + i;
        return 0;
    }
    return EAGAIN;
}

/**
 * @brief Invalidates all bindings without invoking callbacks or reusing a generation.
 * @param key Key returned by pthread_key_create.
 * @return Zero on removal or EINVAL for an invalid key.
 */
extern "C" int pthread_key_delete(pthread_key_t key) noexcept {
    if (!Live(key)) {
        return EINVAL;
    }
    auto&      slot  = g_slots[key % PTHREAD_KEYS_MAX];
    auto       state = static_cast<uintptr_t>(key / PTHREAD_KEYS_MAX);
    const auto next  = state + 1;
    return __atomic_compare_exchange_n(
               &slot.state_, &state, next, false, __ATOMIC_ACQ_REL, __ATOMIC_RELAXED)
               ? 0
               : EINVAL;
}

/**
 * @brief Looks up the calling thread's association for a live key.
 * @param key Key returned by pthread_key_create.
 * @return Stored pointer or null if unbound.
 */
extern "C" void* pthread_getspecific(pthread_key_t key) noexcept {
    if (Live(key)) {
        for (auto* node = Bindings(); node; node = node->next_) {
            if (node->key_ == key) {
                return node->value_;
            }
        }
    }
    return nullptr;
}

/**
 * @brief Installs or clears a pointer without destroying the old value.
 * @param key Key returned by pthread_key_create.
 * @param value Borrowed pointer or null to remove the association.
 * @return Zero or a positive error number without changing errno.
 */
extern "C" int pthread_setspecific(pthread_key_t key, const void* value) noexcept {
    if (!Live(key)) {
        return EINVAL;
    }
    Binding* spare = nullptr;
    for (auto* node = Bindings(); node; node = node->next_) {
        if (node->key_ == key) {
            node->value_ = const_cast<void*>(value);
            return 0;
        }
        if (!node->value_ || !Live(node->key_)) {
            spare = node;
        }
    }
    if (!value) {
        return 0;
    }
    if (!spare) {
        const int saved = errno;
        spare           = static_cast<Binding*>(malloc(sizeof(Binding)));
        errno           = saved;
        if (!spare) {
            return ENOMEM;
        }

        spare->next_ = Bindings();
        Bindings()   = spare;
    }
    spare->key_   = key;
    spare->value_ = const_cast<void*>(value);
    return 0;
}

/**
 * @brief Clear each association before its callback and allow bounded rebinding.
 */
extern "C" void MiniOSReleaseThreadKeys() noexcept {
    for (unsigned round = 0; round < PTHREAD_DESTRUCTOR_ITERATIONS; ++round) {
        bool called = false;
        for (auto* node = Bindings(); node; node = node->next_) {
            called |= Release(node->key_, node->value_);
        }
        if (!called) {
            break;
        }
    }
    while (auto* node = Bindings()) {
        Bindings() = node->next_;
        free(node);
    }
}
