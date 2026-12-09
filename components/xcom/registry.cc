/**
 * @file registry.cc
 * @brief Publishes and retires whole modules through the native component registry.
 */

#include "registry.h"

#include "registry-state.h"
#include "../dll/library.h"

#include <new>
#include <stdexcept>
#include <utility>

namespace XOS::Xcom {

namespace {

/**
 * @brief Acquire a factory from a locked index.
 * @tparam Index Factory index type.
 * @tparam Key Key matching the index.
 * @param index Index protected by the caller's registry lock.
 * @param key Class ID or alias to find.
 * @param entry Receives a shared factory snapshot on success.
 * @return XCOM_OK or XCOM_NOT_FOUND.
 */
template <class Index, class Key>
[[nodiscard]] XcomStatus
FindEntry(const Index& index, const Key& key, std::shared_ptr<Detail::ClassEntry>& entry) {
    const auto found = index.find(key);
    if (found == index.end()) {
        return XCOM_NOT_FOUND;
    }
    entry = found->second;
    return XCOM_OK;
}

/**
 * @brief Convert the native loader's error while preserving its diagnostic.
 * @param error Error from loading the image or resolving its entry point.
 * @param diagnostic Optional writable diagnostic.
 * @return A loader failure or a platform capability error.
 */
[[nodiscard]] XcomStatus ReportLoaderError(const Dll::Error& error, std::string* diagnostic) {
    if (diagnostic) {
        *diagnostic = error.message_;
    }
    return error.code_ == Dll::ErrorCode::UNSUPPORTED ? XCOM_UNSUPPORTED : XCOM_LOAD_FAILED;
}

}  // namespace

/**
 * @brief Allocate an independent registry and its synchronization state.
 */
Registry::Registry() : state_(std::make_unique<Detail::RegistryState>()) {
}

/**
 * @brief Detach registrations before destroying registry state.
 */
Registry::~Registry() {
    Shutdown();
}

/**
 * @brief Access the default registry initialized once for the host.
 * @return Process registry instance.
 */
Registry& Registry::Global() {
    static Registry registry;
    return registry;
}

/**
 * @brief Publish factories whose code is linked into the process.
 * @param module Static descriptor borrowed for this call.
 * @return XCOM_OK or a registration error.
 */
XcomStatus Registry::RegisterModule(const XcomModule& module) {
    return Register(module, {});
}

/**
 * @brief Negotiate the ABI of a DLL and publish its factories.
 * @param path Platform-native library file to load.
 * @param moduleId Receives the ID on success and is cleared on failure.
 * @param diagnostic Optional loader diagnostic.
 * @return XCOM_OK or an ABI, loader or registration error.
 */
XcomStatus
Registry::LoadModule(const std::filesystem::path& path, Id& moduleId, std::string* diagnostic) {
    moduleId = {};
    if (diagnostic) {
        diagnostic->clear();
    }
    {
        const Detail::RegistryLock lock(state_->mutex_);
        if (state_->stopped_) {
            return XCOM_SHUTDOWN;
        }
    }
#if XCOM_HAS_CXX_EXCEPTIONS
    try {
#endif
        const auto library = Dll::Library::Load(path);
        if (!library) {
            return ReportLoaderError(library.GetError(), diagnostic);
        }
        const auto function = library.GetValue().PinFunction<XcomModuleEntry>(XCOM_MODULE_SYMBOL);
        if (!function) {
            return ReportLoaderError(function.GetError(), diagnostic);
        }

        // Alias the loader's owner so the module and its objects share one native pin.
        const auto& entry  = function.GetValue();
        const auto* module = entry.get()(XCOM_ABI_VERSION);
        if (!module) {
            return XCOM_ABI_MISMATCH;
        }
        const auto status = Register(*module, std::shared_ptr<const void>(entry, module));
        if (status == XCOM_OK) {
            moduleId = module->id_;
        }
        return status;
#if XCOM_HAS_CXX_EXCEPTIONS
    } catch (const std::bad_alloc&) {
        return XCOM_OUT_OF_MEMORY;
    }
#endif
}

/**
 * @brief Stage complete indexes before publishing a module under the registry lock.
 * @param module Borrowed module and class descriptors.
 * @param image Native image lifetime shared by the factories.
 * @return XCOM_OK or an error before any entry is published.
 */
XcomStatus Registry::Register(const XcomModule& module, const std::shared_ptr<const void>& image) {
    if (module.abi_version_ != XCOM_ABI_VERSION || module.size_ < sizeof(XcomModule)) {
        return XCOM_ABI_MISMATCH;
    }
    if (module.id_ == Id{} || !module.class_count_ || !module.classes_) {
        return XCOM_INVALID_ARGUMENT;
    }

#if XCOM_HAS_CXX_EXCEPTIONS
    try {
#endif
        // Prepared nodes can be transferred without copying descriptor storage.
        Detail::ClassIndex               classes;
        Detail::ContractIndex            contracts;
        Detail::ModuleIndex::mapped_type entries;
        entries.reserve(module.class_count_);
        for (uint32_t index = 0; index < module.class_count_; ++index) {
            const auto& descriptor = module.classes_[index];
            if (descriptor.id_ == Id{} || !descriptor.create_ ||
                (descriptor.contract_count_ && !descriptor.contracts_)) {
                return XCOM_INVALID_ARGUMENT;
            }
            auto entry     = std::make_shared<Detail::ClassEntry>();
            entry->id_     = descriptor.id_;
            entry->create_ = descriptor.create_;
            entry->image_  = image;
            entry->contracts_.reserve(descriptor.contract_count_);
            for (uint32_t alias = 0; alias < descriptor.contract_count_; ++alias) {
                const auto* name = descriptor.contracts_[alias];
                if (!name || !*name) {
                    return XCOM_INVALID_ARGUMENT;
                }
                const auto& stored = entry->contracts_.emplace_back(name);
                if (!contracts.emplace(stored, entry).second) {
                    return XCOM_ALREADY_REGISTERED;
                }
            }
            if (!classes.emplace(entry->id_, entry).second) {
                return XCOM_ALREADY_REGISTERED;
            }
            entries.emplace_back(std::move(entry));
        }

        const Detail::RegistryLock lock(state_->mutex_);
        if (state_->stopped_) {
            return XCOM_SHUTDOWN;
        }
        if (state_->modules_.contains(module.id_)) {
            return XCOM_ALREADY_REGISTERED;
        }
        for (const auto& [id, entry] : classes) {
            if (state_->classes_.contains(id)) {
                return XCOM_ALREADY_REGISTERED;
            }
        }
        for (const auto& [contract, entry] : contracts) {
            if (state_->contracts_.contains(contract)) {
                return XCOM_ALREADY_REGISTERED;
            }
        }

        // Reserve before publishing so both merges only transfer existing nodes.
        if (contracts.size() > state_->contracts_.max_size() - state_->contracts_.size()) {
            return XCOM_OUT_OF_MEMORY;
        }
        state_->contracts_.reserve(state_->contracts_.size() + contracts.size());
        state_->modules_.try_emplace(module.id_, std::move(entries));
        state_->classes_.merge(classes);
        state_->contracts_.merge(contracts);
        return XCOM_OK;
#if XCOM_HAS_CXX_EXCEPTIONS
    } catch (const std::bad_alloc&) {
        return XCOM_OUT_OF_MEMORY;
    } catch (const std::length_error&) {
        return XCOM_OUT_OF_MEMORY;
    }
#endif
}

/**
 * @brief Detach a module's registrations before releasing any ownership.
 * @param id Module ID to detach.
 * @return XCOM_OK, XCOM_NOT_FOUND, or XCOM_SHUTDOWN.
 */
XcomStatus Registry::UnregisterModule(const Id& id) {
    // Keep every entry alive until the lock has been released.
    Detail::ModuleIndex::mapped_type retired;
    {
        const Detail::RegistryLock lock(state_->mutex_);
        if (state_->stopped_) {
            return XCOM_SHUTDOWN;
        }
        const auto module = state_->modules_.find(id);
        if (module == state_->modules_.end()) {
            return XCOM_NOT_FOUND;
        }
        retired = std::move(module->second);
        state_->modules_.erase(module);
        for (const auto& entry : retired) {
            for (const auto& contract : entry->contracts_) {
                state_->contracts_.erase(contract);
            }
            state_->classes_.erase(entry->id_);
        }
    }
    return XCOM_OK;
}

/**
 * @brief Snapshot class IDs and aliases independently of the native image's lifetime.
 * @param id Registered module UUID.
 * @param classes Destination for copied descriptors.
 * @return XCOM_OK or an error with an empty destination.
 */
XcomStatus Registry::GetModuleClasses(const Id& id, std::vector<ClassInfo>& classes) {
    classes.clear();
#if XCOM_HAS_CXX_EXCEPTIONS
    try {
#endif
        const Detail::RegistryLock lock(state_->mutex_);
        if (state_->stopped_) {
            return XCOM_SHUTDOWN;
        }
        const auto module = state_->modules_.find(id);
        if (module == state_->modules_.end()) {
            return XCOM_NOT_FOUND;
        }
        classes.reserve(module->second.size());
        for (const auto& entry : module->second) {
            classes.push_back({entry->id_, entry->contracts_});
        }
        return XCOM_OK;
#if XCOM_HAS_CXX_EXCEPTIONS
    } catch (const std::bad_alloc&) {
        classes.clear();
        return XCOM_OUT_OF_MEMORY;
    }
#endif
}

/**
 * @brief Resolve the class UUID associated with an alias in the live registry.
 * @param contract Case-sensitive alias.
 * @param id Receives the current CID on success and otherwise the nil UUID.
 * @return XCOM_OK, XCOM_NOT_FOUND, or XCOM_SHUTDOWN.
 */
XcomStatus Registry::GetClassId(std::string_view contract, Id& id) {
    std::shared_ptr<Detail::ClassEntry> entry;
    const auto                          status = Find(contract, entry);
    id                                         = status == XCOM_OK ? entry->id_ : Id{};
    return status;
}

/**
 * @brief Stop publication and release all registered services outside the lock.
 */
void Registry::Shutdown() noexcept {
    Detail::ModuleIndex retired;
    {
        const Detail::RegistryLock lock(state_->mutex_);
        state_->stopped_ = true;
        retired.swap(state_->modules_);
        state_->contracts_.clear();
        state_->classes_.clear();
    }
}

/**
 * @brief Acquire the registration of a class ID before releasing the registry lock.
 * @param id Class UUID.
 * @param entry Receives the class registration on success.
 * @return XCOM_OK, XCOM_NOT_FOUND, or XCOM_SHUTDOWN.
 */
XcomStatus Registry::Find(const Id& id, std::shared_ptr<Detail::ClassEntry>& entry) {
    const Detail::RegistryLock lock(state_->mutex_);
    return state_->stopped_ ? XCOM_SHUTDOWN : FindEntry(state_->classes_, id, entry);
}

/**
 * @brief Find a contract without allocating a lookup string.
 * @param contract Case-sensitive alias.
 * @param entry Receives the class registration on success.
 * @return XCOM_OK, XCOM_NOT_FOUND, or XCOM_SHUTDOWN.
 */
XcomStatus Registry::Find(std::string_view contract, std::shared_ptr<Detail::ClassEntry>& entry) {
    const Detail::RegistryLock lock(state_->mutex_);
    return state_->stopped_ ? XCOM_SHUTDOWN : FindEntry(state_->contracts_, contract, entry);
}

/**
 * @brief Invoke a factory while its registration keeps the code alive.
 * @param entry Owned snapshot of the class registration.
 * @param id Requested interface.
 * @param value Receives an owned reference on success.
 * @param image Receives the matching loader owner.
 * @return XCOM_OK or an error from the factory.
 */
XcomStatus Registry::Create(
    const std::shared_ptr<Detail::ClassEntry>& entry,
    const Id&                                  id,
    XcomInterface&                             value,
    std::shared_ptr<const void>&               image) noexcept {
    const auto status = Detail::ValidateInterface(entry->create_(&id, &value), value);
    if (status == XCOM_OK) {
        image = entry->image_;
    }
    return status;
}

}  // namespace XOS::Xcom
