/**
 * @file loader.cc
 * @brief Publishes validated XCOM modules and pins factory addresses across unloads.
 */

#include "loader.h"

#include "class-entry.h"
#include "thread-model.h"

#include <atomic>
#include <new>
#include <utility>

namespace XOS::Xcom {

/**
 * @brief Detach the module before native finalizers can observe the loader during teardown.
 */
Loader::~Loader() noexcept {
    Unload();
}

/**
 * @brief Take the registration and empty the original loader.
 * @param other Source loader.
 */
Loader::Loader(Loader&& other) noexcept : state_(other.Exchange({})) {
}

/**
 * @brief Transfer the registration and release the previous one after publication.
 * @param other Source loader.
 * @return This loader.
 */
Loader& Loader::operator=(Loader&& other) noexcept {
    if (this != &other) {
        Exchange(other.Exchange({}));
    }
    return *this;
}

/**
 * @brief Report the same native backend availability as the multi-module registry.
 * @return False when only linked components are available.
 */
bool Loader::IsSupported() noexcept {
    return Registry::SupportsDynamicLoading();
}

/**
 * @brief Stage a new plugin in isolation before making it visible to callers.
 * @param path Native library path.
 * @param diagnostic Optional loader or validation diagnostic.
 * @return XCOM_OK after publication, otherwise the failure with the previous plugin intact.
 */
XComStatus Loader::Load(const std::filesystem::path& path, std::string* diagnostic) noexcept {
    if (diagnostic) {
        diagnostic->clear();
    }
#if XCOM_HAS_CXX_EXCEPTIONS
    try {
#endif
        if (!IsSupported()) {
            if (diagnostic) {
                *diagnostic = "Dynamic library loading is unavailable on this target";
            }
            return XCOM_UNSUPPORTED;
        }

        /*
         * No publication lock is held while the OS or plugin executes its initialization code.
         * A duplicate inside a fresh registry can only come from the candidate's own descriptors.
         */
        auto       next   = std::make_shared<State>();
        const auto status = next->registry_.LoadImage(path, next->id_, next->entry_, diagnostic);
        if (status == XCOM_INVALID_ARGUMENT || status == XCOM_ALREADY_REGISTERED) {
            return XCOM_INVALID_COMPONENT;
        }
        if (status != XCOM_OK) {
            return status;
        }
        Exchange(std::move(next));
        return XCOM_OK;
#if XCOM_HAS_CXX_EXCEPTIONS
    } catch (const std::bad_alloc&) {
        return XCOM_OUT_OF_MEMORY;
    } catch (...) {
        return XCOM_LOAD_FAILED;
    }
#endif
}

/**
 * @brief Stop new lookups and release the old registration outside the publication operation.
 */
void Loader::Unload() noexcept {
    Exchange({});
}

/**
 * @brief Test the current registration.
 * @return True for an attached plugin.
 */
bool Loader::IsLoaded() const noexcept {
    return static_cast<bool>(Snapshot());
}

/**
 * @brief Read the ID from one consistent snapshot.
 * @return The registered ID or the nil UUID.
 */
Id Loader::GetModuleId() const noexcept {
    /*
     * Copy the UUID before a replacement can retire the registration.
     */
    const auto state = Snapshot();
    return state ? state->id_ : Id{};
}

/**
 * @brief Copy class metadata while retaining its registry.
 * @param classes Destination for the class IDs and aliases.
 * @return The metadata result, XCOM_UNSUPPORTED or XCOM_NOT_FOUND when detached.
 */
XComStatus Loader::GetClasses(std::vector<ClassInfo>& classes) const {
    /*
     * Keep the registry and its ID paired even when another thread publishes a new module.
     */
    const auto state = Snapshot();
    if (!state) {
        classes.clear();
        return IsSupported() ? XCOM_NOT_FOUND : XCOM_UNSUPPORTED;
    }
    return state->registry_.GetModuleClasses(state->id_, classes);
}

/**
 * @brief Acquire the address resolved during loading.
 * @return Entry sharing ownership of the library, or empty.
 */
Loader::Entry Loader::GetModuleEntry() const noexcept {
    /*
     * Copy the owning entry while its registration is still live.
     */
    const auto state = Snapshot();
    return state ? state->entry_ : Entry{};
}

/**
 * @brief Reuse the image control block for an independently callable factory.
 * @param entry Class record retained by the caller.
 * @return Owning factory address without an additional allocation.
 */
Loader::Factory Loader::PinFactory(const Detail::ClassEntry& entry) noexcept {
    return Factory(entry.image_, entry.create_);
}

/**
 * @brief Acquire ownership before a concurrent unload can destroy the registration.
 * @return Snapshot of the current plugin.
 */
std::shared_ptr<Loader::State> Loader::Snapshot() const noexcept {
#if XCOM_SINGLE_THREADED
    return state_;
#else
    return std::atomic_load_explicit(&state_, std::memory_order_acquire);
#endif
}

/**
 * @brief Replace the published registration in one operation.
 * @param next New registration or empty.
 * @return Old registration, released by the caller after the exchange.
 */
std::shared_ptr<Loader::State> Loader::Exchange(std::shared_ptr<State> next) noexcept {
#if XCOM_SINGLE_THREADED
    return std::exchange(state_, std::move(next));
#else
    return std::atomic_exchange_explicit(&state_, std::move(next), std::memory_order_acq_rel);
#endif
}

}  // namespace XOS::Xcom
