/**
 * @file registry.h
 * @brief Exposes transactional component registration, instance creation and shared services.
 */

#ifndef XOS_XCOM_REGISTRY_H
#define XOS_XCOM_REGISTRY_H

#include "class-info.h"
#include "module-descriptor.h"
#include "xcom-ptr.h"

#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>

namespace XOS::Xcom {

namespace Detail {

struct ClassEntry;
struct RegistryState;

/**
 * @brief Select the only class without enumerating metadata or probing constructors.
 */
struct SingleClass {};

}  // namespace Detail

/**
 * @brief Owns registered component factories and one service instance per registered class.
 * @details Registration, lookup, removal and shutdown can run concurrently. A lookup that
 *          already acquired its factory can finish after removal. Synchronize destruction
 *          against concurrent calls. Registered callbacks can reenter a live registry.
 */
class Registry final {
public:

    /**
     * @brief Create an empty registry with an independent service lifetime.
     * @throws std::bad_alloc If allocating the registry state fails.
     */
    Registry();

    /**
     * @brief Remove every registration and release cached service references.
     */
    ~Registry();

    /**
     * @brief Get the process registry for callers that use the default component scope.
     * @return Registry valid until normal process shutdown.
     * @throws std::bad_alloc If the first call cannot allocate the registry.
     */
    [[nodiscard]] static Registry& Global();

    /**
     * @brief Register all classes in a statically linked module as one transaction.
     * @param module Descriptor and metadata borrowed for the duration of the call.
     * @return XCOM_OK, or an error with no changes to registered classes.
     * @pre Factory and object code remain available for the lifetime of any created objects.
     */
    [[nodiscard]] XComStatus RegisterModule(const XComModule& module);

    /**
     * @brief Validate and register a plugin compiled into the host.
     * @param entry Named entry defined by a linked plugin.
     * @param moduleId Receives its ID on success, otherwise the nil ID.
     * @return XCOM_OK or a descriptor or registration error.
     * @pre The entry and its objects remain linked for the lifetime of the process.
     */
    [[nodiscard]] XComStatus RegisterModule(XComModuleEntry entry, Id& moduleId);

    /**
     * @brief Check whether this build can attempt to load native plugin images.
     * @return True for a native loader, including one without export enumeration.
     */
    [[nodiscard]] static bool SupportsDynamicLoading() noexcept;

    /**
     * @brief Load and register one native image through the repository's dynamic loader.
     * @param path Path to a platform-native image for the current process.
     * @param moduleId Receives the registered ID on success and is cleared on failure.
     * @param diagnostic Optional destination for a native loader error message.
     * @return XCOM_UNSUPPORTED without a native loader, XCOM_LOAD_FAILED for an image failure,
     *         XCOM_ENTRY_NOT_FOUND for a missing export, or the registration result.
     */
    [[nodiscard]] XComStatus
    LoadModule(const std::filesystem::path& path, Id& moduleId, std::string* diagnostic = nullptr);

    /**
     * @brief Remove a module and its contracts from future lookups.
     * @param id Module ID returned by LoadModule or declared by the static module.
     * @return XCOM_OK, XCOM_NOT_FOUND, or XCOM_SHUTDOWN.
     * @details Existing objects and in-flight lookups keep the native image loaded.
     */
    [[nodiscard]] XComStatus UnregisterModule(const Id& id);

    /**
     * @brief Copy the metadata of a module without invoking its factories.
     * @param id Registered module UUID.
     * @param classes Receives class metadata in descriptor order, or is cleared on failure.
     * @return XCOM_OK or a lookup or allocation error.
     */
    [[nodiscard]] XComStatus GetModuleClasses(const Id& id, std::vector<ClassInfo>& classes);

    /**
     * @brief Get the class UUID currently registered under a contract name.
     * @param contract Case-sensitive contract alias.
     * @param id Receives the CID on success and is cleared on failure.
     * @return XCOM_OK, XCOM_NOT_FOUND, or XCOM_SHUTDOWN.
     */
    [[nodiscard]] XComStatus GetClassId(std::string_view contract, Id& id);

    /**
     * @brief End registrations and future lookups and drop cached service references.
     * @details Can be called repeatedly. Already acquired factories can still finish.
     */
    void Shutdown() noexcept;

    /**
     * @brief Construct a new instance from a registered class or contract ID.
     * @tparam Key Either an Id or a value convertible to std::string_view.
     * @tparam Interface Tag corresponding to the requested interface.
     * @param key Class ID or contract alias.
     * @param result Receives the owned instance on success and is cleared on failure.
     * @return XCOM_OK or a lookup or construction error.
     */
    template <class Interface, class Key>
    [[nodiscard]] XComStatus CreateInstance(const Key& key, XComPtr<Interface>& result) {
        std::shared_ptr<Detail::ClassEntry>  entry;
        XComInterface                        value{};
        std::shared_ptr<Detail::ModuleImage> image;
        auto                                 status = Find(key, entry);
        if (status == XCOM_OK) {
            status = Create(entry, Interface::id_, value, image);
        }
        if (status == XCOM_OK) {
            status = Detail::BindInterface<Interface>(value, image);
        }
        result =
            status == XCOM_OK ? XComPtr<Interface>(value, std::move(image)) : XComPtr<Interface>{};
        return status;
    }

    /**
     * @brief Create an instance when the caller only needs to check whether it succeeded.
     * @tparam Interface Requested interface tag.
     * @tparam Key Class ID or contract alias type.
     * @param key Class ID or contract alias.
     * @return Owning pointer on success, otherwise an empty pointer.
     */
    template <class Interface, class Key>
    [[nodiscard]] XComPtr<Interface> CreateInstance(const Key& key) {
        XComPtr<Interface> result;
        static_cast<void>(CreateInstance(key, result));
        return result;
    }

    /**
     * @brief Acquire an interface on the class's shared service, creating it once if needed.
     * @tparam Key Either an Id or a value convertible to std::string_view.
     * @tparam Interface Tag corresponding to the requested interface.
     * @param key Class ID or contract alias.
     * @param result Receives the owned interface on success and is cleared on failure.
     * @return XCOM_OK or a lookup, construction or service cycle error.
     */
    template <class Interface, class Key>
    [[nodiscard]] XComStatus GetService(const Key& key, XComPtr<Interface>& result) {
        std::shared_ptr<Detail::ClassEntry> entry;
        const XComPtr<>*                    service = nullptr;
        auto                                status  = Find(key, entry);
        if (status == XCOM_OK) {
            status = ResolveService(*entry, service);
        }
        if (status != XCOM_OK) {
            result.Reset();
            return status;
        }
        return service->QueryInterface(result);
    }

    /**
     * @brief Acquire a shared service when detailed lookup errors are unnecessary.
     * @tparam Interface Requested interface tag.
     * @tparam Key Class ID or contract alias type.
     * @param key Class ID or contract alias.
     * @return Owning pointer on success, otherwise an empty pointer.
     */
    template <class Interface, class Key>
    [[nodiscard]] XComPtr<Interface> GetService(const Key& key) {
        XComPtr<Interface> result;
        static_cast<void>(GetService(key, result));
        return result;
    }

private:

    friend class Loader;

    /**
     * @brief Typed entry address sharing ownership of its defining library.
     */
    using PinnedEntry = std::shared_ptr<std::remove_pointer_t<XComModuleEntry>>;

    /**
     * @brief Validate a module and retain its entry only after successful registration.
     * @param path Native library path.
     * @param moduleId Receives the registered module ID, cleared on failure.
     * @param entry Receives the owning ABI entry, empty on failure.
     * @param diagnostic Optional failure description, cleared before loading.
     * @return A registration result or a distinct image, entry or ABI error.
     */
    [[nodiscard]] XComStatus LoadImage(
        const std::filesystem::path& path,
        Id&                          moduleId,
        PinnedEntry&                 entry,
        std::string*                 diagnostic);

    /**
     * @brief Register a descriptor and pin the defining image for future operations.
     * @param module Descriptor valid for this call.
     * @param image Loader lifetime owner, empty for a statically linked module.
     * @return XCOM_OK or an error before anything is published.
     */
    [[nodiscard]] XComStatus Register(
        const XComModule&                  module,
        const std::shared_ptr<const void>& image);

    /**
     * @brief Resolve the sole class in a loader's private registry.
     * @param selection Request to reject ambiguous registrations.
     * @param entry Receives the factory's lifetime on success.
     * @return XCOM_OK, XCOM_NOT_FOUND, XCOM_AMBIGUOUS_CLASS or XCOM_SHUTDOWN.
     */
    [[nodiscard]] XComStatus Find(
        Detail::SingleClass                  selection,
        std::shared_ptr<Detail::ClassEntry>& entry);

    /**
     * @brief Look up a factory by class UUID.
     * @param id Class ID to resolve.
     * @param entry Receives the factory's lifetime on success.
     * @return XCOM_OK, XCOM_NOT_FOUND, or XCOM_SHUTDOWN.
     */
    [[nodiscard]] XComStatus Find(const Id& id, std::shared_ptr<Detail::ClassEntry>& entry);

    /**
     * @brief Look up a factory by its case-sensitive contract alias.
     * @param contract Alias to resolve.
     * @param entry Receives the factory's lifetime on success.
     * @return XCOM_OK, XCOM_NOT_FOUND, or XCOM_SHUTDOWN.
     */
    [[nodiscard]] XComStatus Find(
        std::string_view                     contract,
        std::shared_ptr<Detail::ClassEntry>& entry);

    /**
     * @brief Invoke a factory outside the registry lock.
     * @param entry Shared registration keeping the factory's code available.
     * @param id Requested interface.
     * @param value Receives an owned interface on success.
     * @param image Receives the interface's native image owner on success.
     * @return XCOM_OK or a factory error.
     */
    [[nodiscard]] static XComStatus Create(
        const std::shared_ptr<Detail::ClassEntry>& entry,
        const Id&                                  id,
        XComInterface&                             value,
        std::shared_ptr<Detail::ModuleImage>&      image) noexcept;

    /**
     * @brief Resolve a cached service or coordinate its initial construction.
     * @param entry Registration kept alive by the caller.
     * @param service Receives a pointer valid while entry is retained.
     * @return XCOM_OK or a construction, allocation or service cycle error.
     */
    [[nodiscard]] static XComStatus ResolveService(
        Detail::ClassEntry& entry,
        const XComPtr<>*&   service);

    /**
     * @brief Owns the registry indexes and their synchronization state.
     */
    std::unique_ptr<Detail::RegistryState> state_;
};

}  // namespace XOS::Xcom

#endif  // XOS_XCOM_REGISTRY_H
