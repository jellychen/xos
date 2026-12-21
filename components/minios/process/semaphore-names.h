/**
 * @file semaphore-names.h
 * @brief Transactional named semaphore publication under the native syscall owner.
 */

#ifndef MINIOS_PROCESS_SEMAPHORE_NAMES_H
#define MINIOS_PROCESS_SEMAPHORE_NAMES_H

#include "abi/file.h"
#include "abi/semaphore.h"
#include "abi/syscall.h"
#include "kernel/frame-allocator.h"
#include "kernel/text.h"

namespace XOS::MiniOS::Detail {

/**
 * @brief One reachable name retaining a page independently of user mappings.
 * @tparam Page Native backing reference, either a physical address or a shared page owner.
 */
template <typename Page>
struct SemaphoreName {
    /**
     * @brief Next live name, possibly in a different mount namespace.
     */
    SemaphoreName* next_;

    /**
     * @brief One reference owned by the name until unlink or namespace teardown.
     */
    Page page_;

    /**
     * @brief Mount root defining lookup visibility.
     */
    unsigned root_;

    /**
     * @brief Permission bits for subsequent opens by the system's single identity.
     */
    unsigned mode_;

    /**
     * @brief Absolute name, including its terminating zero.
     */
    char name_[64];
};

/**
 * @brief Serializes lookup and publication through the calling kernel's syscall gate.
 * @tparam Page Backing reference type with a null failure value.
 * @tparam Create Allocates one initialized page for a validated token count.
 * @tparam Release Drops a name's reference without invalidating existing mappings.
 */
template <typename Page, Page (*Create)(unsigned) noexcept, void (*Release)(Page) noexcept>
class SemaphoreNames {
public:

    /**
     * @brief Acquires a mapping before making a new name visible.
     * @tparam Attach Mapping callback returning an address or negative error.
     * @param root Mount root of the calling process.
     * @param name Validated absolute name.
     * @param flags Encoded native open flags and permission bits.
     * @param initial Requested initial token count for a new object.
     * @param remove True for unlink.
     * @param attach Retains one mapping reference on success.
     * @return User address, zero for unlink or a negative error.
     */
    template <typename Attach>
    [[nodiscard]] intptr_t Access(
        unsigned    root,
        const char* name,
        unsigned    flags,
        uintptr_t   initial,
        bool        remove,
        Attach      attach) noexcept {
        using namespace Abi;
        constexpr unsigned accepted =
            kCreate | kExclusive | kOpenCloseOnExec | kSemaphoreModeMask | kSemaphoreModePresent;
        if (!remove && (flags & ~accepted)) {
            return -kInvalid;
        }
        auto** link = &first_;
        while (*link && ((*link)->root_ != root || !MatchesText((*link)->name_, name))) {
            link = &(*link)->next_;
        }
        if (remove) {
            if (!*link) {
                return -kNoEntry;
            }
            Drop(link);
            return 0;
        }
        if (auto* existing = *link) {
            if ((flags & kCreate) && (flags & kExclusive)) {
                return -kExists;
            }
            if ((existing->mode_ & 0600u) != 0600u) {
                return -kAccess;
            }
            return attach(existing->page_);
        }
        if (!(flags & kCreate)) {
            return -kNoEntry;
        }
        if (initial > SEM_VALUE_MAX) {
            return -kInvalid;
        }
        auto* entry = names_.Create();
        if (!entry) {
            return -kNoMemory;
        }
        entry->page_ = Create(static_cast<unsigned>(initial));
        if (!entry->page_) {
            names_.Destroy(*entry);
            return -kNoMemory;
        }
        const auto result = attach(entry->page_);
        if (result < 0) {
            Release(entry->page_);
            names_.Destroy(*entry);
            return result;
        }
        entry->root_ = root;
        entry->mode_ = flags & kSemaphoreModePresent
                           ? (flags & kSemaphoreModeMask) >> kSemaphoreModeShift
                           : 0600u;
        CopyText(entry->name_, name);
        entry->next_ = first_;
        first_       = entry;
        return result;
    }

    /**
     * @brief Removes all names in a retired mount namespace.
     * @param root Root being destroyed.
     */
    void Remove(unsigned root) noexcept {
        for (auto** link = &first_; *link;) {
            if ((*link)->root_ == root) {
                Drop(link);
            } else {
                link = &(*link)->next_;
            }
        }
    }

private:

    /**
     * @brief Detaches a live name before releasing its backing reference.
     * @param link List position containing the entry.
     */
    void Drop(SemaphoreName<Page>** link) noexcept {
        auto* entry = *link;
        *link       = entry->next_;
        Release(entry->page_);
        names_.Destroy(*entry);
    }

    /**
     * @brief Metadata allocated on demand and returned after unlink.
     */
    KernelObjectPool<SemaphoreName<Page>> names_{};

    /**
     * @brief Head of the live namespace, with no entries for detached objects.
     */
    SemaphoreName<Page>* first_ = nullptr;
};

}  // namespace XOS::MiniOS::Detail

#endif
