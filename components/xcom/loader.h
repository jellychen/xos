/**
 * @file loader.h
 * @brief Loads one native XCOM plugin and owns its isolated factory registrations.
 */

#ifndef XOS_XCOM_LOADER_H
#define XOS_XCOM_LOADER_H

#include "registry.h"

#include <filesystem>
#include <memory>
#include <string>
#include <type_traits>
#include <vector>

namespace XOS::Xcom {

/**
 * @brief Owns one replaceable plugin without publishing classes to the global registry.
 * @details Load, Unload and lookups may run concurrently. Each operation observes one complete
 *          module. Existing function handles and XComPtr instances keep their image alive.
 *          Synchronize destruction and moves against other operations on the same loader.
 */
class Loader final {
public:

    /**
     * @brief Owning address of the versioned XcomGetModule export.
     */
    using Entry = Registry::PinnedEntry;

    /**
     * @brief Owning address of a factory for one CID. Call through get() while retaining the owner.
     */
    using Factory = std::shared_ptr<std::remove_pointer_t<XcomFactory>>;

    /**
     * @brief Create an empty loader without allocating registry storage.
     */
    Loader() noexcept = default;

    /**
     * @brief Release this loader's registration before destroying its publication slot.
     */
    ~Loader() noexcept;

    /**
     * @brief Transfer a loaded module and leave the source empty.
     * @param other Loader to move from.
     */
    Loader(Loader&& other) noexcept;

    /**
     * @brief Retire the current module and transfer ownership from another loader.
     * @param other Loader to move from.
     * @return This loader.
     */
    Loader& operator=(Loader&& other) noexcept;

    /**
     * @brief Check native loading capability without opening a file or creating a registry.
     * @return True when the target has a native loader, even without export enumeration.
     */
    [[nodiscard]] static bool IsSupported() noexcept;

    /**
     * @brief Load a trusted native plugin, replacing the current module only on success.
     * @param path Absolute or working-directory-relative library path.
     * @param diagnostic Optional failure description, cleared on success.
     * @return XCOM_OK, XCOM_UNSUPPORTED, XCOM_LOAD_FAILED, XCOM_ENTRY_NOT_FOUND,
     *         XCOM_ABI_MISMATCH, XCOM_INVALID_COMPONENT or XCOM_OUT_OF_MEMORY.
     */
    [[nodiscard]] XcomStatus Load(
        const std::filesystem::path& path,
        std::string*                 diagnostic = nullptr) noexcept;

    /**
     * @brief Detach the current plugin. Repeated calls on an empty loader have no effect.
     * @details Final native unload waits for outstanding calls, factory handles and objects.
     */
    void Unload() noexcept;

    /**
     * @brief Check whether this loader currently owns a validated module.
     * @return True when a plugin is attached.
     */
    [[nodiscard]] bool IsLoaded() const noexcept;

    /**
     * @brief Read the current module's UUID.
     * @return The module ID, or the nil UUID when empty.
     */
    [[nodiscard]] Id GetModuleId() const noexcept;

    /**
     * @brief Copy the available class IDs and contracts in declaration order.
     * @param classes Destination for independent metadata, cleared on failure.
     * @return XCOM_OK, XCOM_UNSUPPORTED, XCOM_NOT_FOUND when empty, or an allocation error.
     */
    [[nodiscard]] XcomStatus GetClasses(std::vector<ClassInfo>& classes) const;

    /**
     * @brief Acquire the typed module entry without performing another symbol lookup.
     * @return A pinned entry, or an empty handle when no module is loaded.
     */
    [[nodiscard]] Entry GetModuleEntry() const noexcept;

    /**
     * @brief Acquire a typed class factory for direct C ABI calls.
     * @tparam Key Class UUID or contract alias.
     * @param key Class to look up in the current module.
     * @return A pinned factory, or an empty handle for a missing module or class.
     * @details Keep the factory alive through the last Release of any raw interface it produces.
     *          CreateInstance handles this lifetime automatically for C++ callers.
     */
    template <class Key>
    [[nodiscard]] Factory GetFactory(const Key& key) const {
        /*
         * The local snapshot guards the lookup until the returned handle can own the image.
         */
        const auto                          state = Snapshot();
        std::shared_ptr<Detail::ClassEntry> entry;
        if (!state || state->registry_.Find(key, entry) != XCOM_OK) {
            return {};
        }
        return PinFactory(*entry);
    }

    /**
     * @brief Create an instance whose ownership includes its native library.
     * @tparam Interface Requested interface tag.
     * @tparam Key Class UUID or contract alias.
     * @param key Class to activate.
     * @param result Output owner, cleared on failure.
     * @return XCOM_UNSUPPORTED without a native loader, XCOM_NOT_FOUND if empty or
     *         unregistered, otherwise the factory result.
     */
    template <class Interface, class Key>
    [[nodiscard]] XcomStatus CreateInstance(const Key& key, XComPtr<Interface>& result) const {
        /*
         * Hold the same registration through the entire factory call, including reentry.
         */
        const auto state = Snapshot();
        if (!state) {
            result.Reset();
            return IsSupported() ? XCOM_NOT_FOUND : XCOM_UNSUPPORTED;
        }
        return state->registry_.CreateInstance(key, result);
    }

    /**
     * @brief Create an instance when only success or failure is needed.
     * @tparam Interface Requested interface tag.
     * @tparam Key Class UUID or contract alias.
     * @param key Class to activate.
     * @return Owning interface, or empty on failure.
     */
    template <class Interface, class Key>
    [[nodiscard]] XComPtr<Interface> CreateInstance(const Key& key) const {
        /*
         * The status overload clears the owner for every failure.
         */
        XComPtr<Interface> result;
        static_cast<void>(CreateInstance(key, result));
        return result;
    }

private:

    /**
     * @brief One complete registration published only after its ABI and classes are validated.
     */
    struct State {
        /**
         * @brief Private indexes for this module's classes and aliases.
         */
        Registry registry_;

        /**
         * @brief Negotiated module UUID.
         */
        Id id_{};

        /**
         * @brief Native entry sharing the image lifetime with the registered factories.
         */
        Entry entry_;
    };

    /**
     * @brief Pin the factory address independently of its registry entry.
     * @param entry Validated class registration.
     * @return Typed address sharing the native image owner.
     */
    [[nodiscard]] static Factory PinFactory(const Detail::ClassEntry& entry) noexcept;

    /**
     * @brief Take an owning snapshot before accessing the current registration.
     * @return Current module, or empty.
     */
    [[nodiscard]] std::shared_ptr<State> Snapshot() const noexcept;

    /**
     * @brief Publish a complete registration and return the detached one for deferred destruction.
     * @param next New registration, or empty to detach.
     * @return Previous registration.
     */
    std::shared_ptr<State> Exchange(std::shared_ptr<State> next) noexcept;

    /**
     * @brief Published module, accessed atomically on threaded targets.
     */
    std::shared_ptr<State> state_;
};

}  // namespace XOS::Xcom

#endif  // XOS_XCOM_LOADER_H
