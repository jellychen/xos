/**
 * @file pthread-local.cc
 * @brief Retryable initialization and generation-tagged pthread keys.
 */

#include "user/thread-binding.h"
#include "user/include/pthread.h"

#include "abi/syscall.h"
#include "user/include/errno.h"
#include "user/include/stdlib.h"
#include "user/include/unistd.h"
#include "user/thread-word.h"

namespace {

using Destructor                  = void (*)(void*);
constexpr uint32_t      kComplete = UINT32_MAX;
constexpr pthread_key_t kReserved = UINT64_MAX;

struct Slot {
    /**
     * @brief Thread-specific key associated with the destructor.
     */
    pthread_key_t key_;

    /**
     * @brief Callback for a non-null value at thread exit.
     */
    Destructor destroy_;
};

using XOS::MiniOS::User::Detail::Binding;

constinit Slot     g_slots[PTHREAD_KEYS_MAX]{};
constinit uint64_t g_generation = 0;

/**
 * @brief Only a thread with non-null associations allocates binding nodes.
 */
Binding*& Bindings() noexcept {
    constexpr auto offset = XOS::MiniOS::Abi::kCleanupHeadOffset + sizeof(void*);
    return *reinterpret_cast<Binding**>(reinterpret_cast<uintptr_t>(MiniOSErrno()) + offset);
}

bool Live(pthread_key_t key) noexcept {
    return key && key != kReserved &&
           __atomic_load_n(&g_slots[key % PTHREAD_KEYS_MAX].key_, __ATOMIC_ACQUIRE) == key;
}

void ResetOnce(void* object) noexcept {
    auto* control = static_cast<pthread_once_t*>(object);
    __atomic_store_n(control, 0u, __ATOMIC_RELEASE);
    XOS::MiniOS::User::WakeThreadWord(control, INT32_MAX);
}
}  // namespace

extern "C" int pthread_once(pthread_once_t* control, void (*initialize)()) noexcept {
    if (!control || !initialize) {
        return EINVAL;
    }

    auto state = __atomic_load_n(control, __ATOMIC_ACQUIRE);
    if (state == kComplete) {
        return 0;
    }

    /*
     * A child may inherit an in-progress initializer whose thread vanished at fork.
     */
    const uint32_t process = getpid();
    while (state != kComplete) {
        if (state != process) {
            if (!__atomic_compare_exchange_n(
                    control, &state, process, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
                continue;
            }
            pthread_cleanup_push(ResetOnce, control);
            initialize();
            pthread_cleanup_pop(0);
            __atomic_store_n(control, kComplete, __ATOMIC_RELEASE);
            XOS::MiniOS::User::WakeThreadWord(control, INT32_MAX);
            return 0;
        }
        XOS::MiniOS::User::WaitThreadWord(control, process, nullptr, CLOCK_MONOTONIC);
        state = __atomic_load_n(control, __ATOMIC_ACQUIRE);
    }
    return 0;
}

extern "C" int pthread_key_create(pthread_key_t* key, Destructor destroy) noexcept {
    if (!key) {
        return EINVAL;
    }
    for (unsigned i = 0; i < PTHREAD_KEYS_MAX; ++i) {
        Slot&         slot  = g_slots[i];
        pthread_key_t empty = 0;
        if (!__atomic_compare_exchange_n(
                &slot.key_, &empty, kReserved, false, __ATOMIC_ACQ_REL, __ATOMIC_RELAXED)) {
            continue;
        }

        const uint64_t generation = __atomic_add_fetch(&g_generation, 1, __ATOMIC_RELAXED);
        *key                      = generation * PTHREAD_KEYS_MAX + i;
        __atomic_store_n(&slot.destroy_, destroy, __ATOMIC_RELEASE);
        __atomic_store_n(&slot.key_, *key, __ATOMIC_RELEASE);
        return 0;
    }

    return EAGAIN;
}

extern "C" int pthread_key_delete(pthread_key_t key) noexcept {
    if (!key || key == kReserved) {
        return EINVAL;
    }

    auto& slot = g_slots[key % PTHREAD_KEYS_MAX];
    return __atomic_compare_exchange_n(
               &slot.key_, &key, 0, false, __ATOMIC_ACQ_REL, __ATOMIC_RELAXED)
               ? 0
               : EINVAL;
}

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
            const auto key = node->key_;
            if (!node->value_ || !Live(key)) {
                continue;
            }

            const auto destroy =
                __atomic_load_n(&g_slots[key % PTHREAD_KEYS_MAX].destroy_, __ATOMIC_ACQUIRE);
            void* value  = node->value_;
            node->value_ = nullptr;
            if (destroy && Live(key)) {
                called = true;
                destroy(value);
            }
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
