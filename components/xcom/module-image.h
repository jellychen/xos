/**
 * @file module-image.h
 * @brief Keeps a dynamic library and its adapted method tables alive as a unit.
 */

#ifndef XOS_XCOM_MODULE_IMAGE_H
#define XOS_XCOM_MODULE_IMAGE_H

#include "interface.h"
#include "thread-model.h"

#include <memory>
#include <utility>
#include <vector>
#if !XCOM_SINGLE_THREADED
#include <mutex>
#endif

namespace XOS::Xcom::Detail {

/**
 * @brief Owns native code and immutable local tables for one module registration.
 * @details Exact layout matches never access the cache. Each adapted table lives until
 *          the final object or factory releases the registration's code.
 */
class ModuleImage final {
public:

    /**
     * @brief Pin the underlying library before publishing any table.
     * @param native Owning library reference, empty for linked code.
     */
    explicit ModuleImage(std::shared_ptr<const void> native = {}) noexcept
        : native_(std::move(native)) {
    }

    /**
     * @brief Find or construct a typed table using compatible provider methods.
     * @tparam Interface Generated consumer view.
     * @param source Provider table with the same IID and a different layout.
     * @return Stable local table prefix or null when a required method is absent.
     * @throws std::bad_alloc If the table or its cache entry cannot be allocated.
     */
    template <class Interface>
    [[nodiscard]] const XComInterfaceOps* Adapt(const XComInterfaceOps* source) {
        /*
         * Publish immutable tables only. Never invoke a provider callback under the lock.
         */
        {
#if !XCOM_SINGLE_THREADED
            const std::lock_guard lock(mutex_);
#endif
            if (const auto* existing = Find(source, &Interface::layout_)) {
                return existing;
            }
        }

        /*
         * Retain the provider's identity and reference operations. The local field order
         * and method lookup function must describe the newly constructed table.
         */
        auto table           = std::make_shared<typename Interface::VTable>();
        table->base_         = *source;
        table->base_.layout_ = &Interface::layout_;
        if (!Interface::Methods::Bind(*source, *table)) {
            return nullptr;
        }

        /*
         * A concurrent caller may have installed the same mapping during construction.
         * Aliasing ownership keeps the actual typed table independent of vector relocation.
         */
#if !XCOM_SINGLE_THREADED
        const std::lock_guard lock(mutex_);
#endif
        if (const auto* existing = Find(source, &Interface::layout_)) {
            return existing;
        }
        const auto* prefix = &table->base_;
        tables_.push_back(
            {source, std::shared_ptr<const XComInterfaceOps>(std::move(table), prefix)});
        return prefix;
    }

private:

    /**
     * @brief One mapping from a provider's static table to a specific consumer layout.
     */
    struct Entry {
        /**
         * @brief Original table in the pinned image.
         */
        const XComInterfaceOps* source_;

        /**
         * @brief Owning alias of the local table prefix.
         */
        std::shared_ptr<const XComInterfaceOps> local_;
    };

    /**
     * @brief Search the normally small set of nonidentical layouts for this registration.
     * @param source Exact provider table, distinguishing different implementations.
     * @param layout Consumer's static layout, identifying its concrete C++ table type.
     * @return Cached prefix or null on first use.
     * @pre The caller holds the cache lock on multithreaded targets.
     */
    [[nodiscard]] const XComInterfaceOps* Find(
        const XComInterfaceOps*    source,
        const XComInterfaceLayout* layout) const noexcept {
        for (const auto& item : tables_) {
            if (item.source_ == source && item.local_->layout_ == layout) {
                return item.local_.get();
            }
        }
        return nullptr;
    }

    /**
     * @brief Native owner destroyed after all tables.
     */
    std::shared_ptr<const void> native_;

#if !XCOM_SINGLE_THREADED
    /**
     * @brief Guards cache lookup and publication only.
     */
    std::mutex mutex_;
#endif

    /**
     * @brief Stable heap tables scoped to the current load, never reused across reloads.
     */
    std::vector<Entry> tables_;
};

}  // namespace XOS::Xcom::Detail

#endif  // XOS_XCOM_MODULE_IMAGE_H
