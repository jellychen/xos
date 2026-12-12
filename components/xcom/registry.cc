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
[[nodiscard]] XComStatus
FindEntry(const Index& index, const Key& key, std::shared_ptr<Detail::ClassEntry>& entry) {
    const auto found = index.find(key);
    if (found == index.end()) {
        return XCOM_NOT_FOUND;
    }
    entry = found->second;
    return XCOM_OK;
}

/**
 * @brief Preserve a native loader diagnostic and identify the failed operation.
 * @param error Error from opening the image or resolving the module entry.
 * @param failure Status to use for an available operation that failed.
 * @param diagnostic Optional writable diagnostic.
 * @return A loader failure or a platform capability error.
 */
[[nodiscard]] XComStatus
ReportLoaderError(const Dll::Error& error, XComStatus failure, std::string* diagnostic) {
    if (diagnostic) {
        *diagnostic = failure == XCOM_ENTRY_NOT_FOUND ? "Cannot resolve " XCOM_MODULE_SYMBOL ": "
                                                      : "Cannot open library: ";
        diagnostic->append(error.message_);
    }
    return error.code_ == Dll::ErrorCode::UNSUPPORTED ? XCOM_UNSUPPORTED : failure;
}

/**
 * @brief Check a resolved address against the image's own exports when metadata is available.
 * @param library Open image retaining the resolved entry point.
 * @param diagnostic Optional failure detail from the export reader.
 * @return XCOM_OK when callable or metadata is unavailable, XCOM_ENTRY_NOT_FOUND for
 *         an absent or data export, or XCOM_LOAD_FAILED for a broken export table.
 */
[[nodiscard]] XComStatus CheckModuleEntry(const Dll::Library& library, std::string* diagnostic) {
    /*
     * POSIX backends without enumeration still support the named entry.
     * Where available, metadata can reject a same-name variable before calling its address.
     */
    if (Dll::IsCurrentSystemSupported() != SystemSupport::SUPPORTED) {
        return XCOM_OK;
    }
    const auto exports = library.GetExportSnapshot();
    if (!exports) {
        if (exports.GetError().code_ == Dll::ErrorCode::UNSUPPORTED) {
            return XCOM_OK;
        }
        if (diagnostic) {
            *diagnostic = "Cannot inspect library exports: ";
            diagnostic->append(exports.GetError().message_);
        }
        return XCOM_LOAD_FAILED;
    }

    /*
     * The named lookup selects the default export. Ignore other ELF symbol versions.
     */
    for (const auto& symbol : *exports.GetValue()) {
        if (symbol.name_ == XCOM_MODULE_SYMBOL && symbol.is_default_version_) {
            if (symbol.kind_ != Dll::ExportKind::DATA) {
                return XCOM_OK;
            }
            if (diagnostic) {
                *diagnostic = XCOM_MODULE_SYMBOL " is a data export, expected a function";
            }
            return XCOM_ENTRY_NOT_FOUND;
        }
    }
    if (diagnostic) {
        *diagnostic = "Library does not export " XCOM_MODULE_SYMBOL;
    }
    return XCOM_ENTRY_NOT_FOUND;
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
XComStatus Registry::RegisterModule(const XComModule& module) {
    return Register(module, {});
}

/**
 * @brief Register a linked module through its native descriptor.
 * @param entry Linked plugin entry point, called outside the registry lock.
 * @param moduleId Receives the module UUID on successful publication.
 * @return Registration result, or an argument or ABI error.
 */
XComStatus Registry::RegisterModule(XComModuleEntry entry, Id& moduleId) {
    moduleId = {};
    if (!entry) {
        return XCOM_INVALID_ARGUMENT;
    }
    {
        const Detail::RegistryLock lock(state_->mutex_);
        if (state_->stopped_) {
            return XCOM_SHUTDOWN;
        }
    }
    const auto* module = entry();
    if (!module) {
        return XCOM_ABI_MISMATCH;
    }
    const auto status = RegisterModule(*module);
    if (status == XCOM_OK) {
        moduleId = module->id_;
    }
    return status;
}

/**
 * @brief Query native entry lookup independently of export enumeration.
 * @return True when a native loader backend is present.
 */
bool Registry::SupportsDynamicLoading() noexcept {
    return Dll::SupportsDynamicLoading();
}

/**
 * @brief Read the descriptor of a DLL and publish its factories.
 * @param path Platform-native library file to load.
 * @param moduleId Receives the ID on success and is cleared on failure.
 * @param diagnostic Optional loader diagnostic.
 * @return XCOM_OK or an ABI, loader or registration error.
 */
XComStatus
Registry::LoadModule(const std::filesystem::path& path, Id& moduleId, std::string* diagnostic) {
    /*
     * Register the classes without retaining a separately callable entry.
     */
    PinnedEntry entry;
    return LoadImage(path, moduleId, entry, diagnostic);
}

/**
 * @brief Resolve the pinned native entry once and publish its classes transactionally.
 * @param path Native library path.
 * @param moduleId Receives the registered module ID on success.
 * @param entry Receives the owning entry address only on success.
 * @param diagnostic Optional diagnostic cleared before the attempt.
 * @return Native loading, descriptor validation or registration result.
 */
XComStatus Registry::LoadImage(
    const std::filesystem::path& path,
    Id&                          moduleId,
    PinnedEntry&                 entry,
    std::string*                 diagnostic) {
    moduleId = {};
    entry.reset();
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
        if (!SupportsDynamicLoading()) {
            if (diagnostic) {
                *diagnostic = "Dynamic library loading is unavailable on this target";
            }
            return XCOM_UNSUPPORTED;
        }

        /*
         * A failed open, a missing symbol and a malformed export table need different
         * diagnostics. Keep the image alive during all three checks.
         */
        const auto library = Dll::Library::Load(path);
        if (!library) {
            return ReportLoaderError(library.GetError(), XCOM_LOAD_FAILED, diagnostic);
        }
        auto function = library.GetValue().PinFunction<XComModuleEntry>(XCOM_MODULE_SYMBOL);
        if (!function) {
            return ReportLoaderError(function.GetError(), XCOM_ENTRY_NOT_FOUND, diagnostic);
        }
        if (const auto checked = CheckModuleEntry(library.GetValue(), diagnostic);
            checked != XCOM_OK) {
            return checked;
        }

        /*
         * Each published factory and the exported function share one image control block.
         */
        const auto& pinned = function.GetValue();
        const auto* module = pinned.get()();
        if (!module) {
            if (diagnostic) {
                *diagnostic = XCOM_MODULE_SYMBOL " returned a null module descriptor";
            }
            return XCOM_ABI_MISMATCH;
        }
        const auto status = Register(*module, std::shared_ptr<const void>(pinned, module));
        if (status == XCOM_OK) {
            moduleId = module->id_;
            entry    = std::move(function).GetValue();
        } else if (diagnostic) {
            switch (status) {
            case XCOM_ABI_MISMATCH: *diagnostic = "Incompatible XCOM module descriptor size"; break;
            case XCOM_INVALID_ARGUMENT:
                *diagnostic = "Invalid XCOM module ID, class factory or contract";
                break;
            case XCOM_ALREADY_REGISTERED:
                *diagnostic = "Duplicate XCOM module ID, class ID or contract";
                break;
            default: *diagnostic = "Cannot register XCOM module"; break;
            }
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
XComStatus Registry::Register(const XComModule& module, const std::shared_ptr<const void>& image) {
    if (module.size_ != sizeof(XComModule)) {
        return XCOM_ABI_MISMATCH;
    }
    if (module.id_ == Id{} || !module.class_count_ || !module.classes_) {
        return XCOM_INVALID_ARGUMENT;
    }

#if XCOM_HAS_CXX_EXCEPTIONS
    try {
#endif
        /*
         * All classes in one native image share a mapping cache. Linked modules pay no
         * additional ownership cost for matching interfaces.
         */
        const auto lifetime = image ? std::make_shared<Detail::ModuleImage>(image) : nullptr;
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
            entry->image_  = lifetime;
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
XComStatus Registry::UnregisterModule(const Id& id) {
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
XComStatus Registry::GetModuleClasses(const Id& id, std::vector<ClassInfo>& classes) {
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
XComStatus Registry::GetClassId(std::string_view contract, Id& id) {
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
 * @brief Select a unique factory under the same lock used for explicit class lookup.
 * @param selection Implicit class selection requested by a loader.
 * @param entry Receives the registration only when exactly one class exists.
 * @return Lookup status without invoking any component.
 */
XComStatus Registry::Find(
    [[maybe_unused]] Detail::SingleClass selection,
    std::shared_ptr<Detail::ClassEntry>& entry) {
    const Detail::RegistryLock lock(state_->mutex_);
    if (state_->stopped_) {
        return XCOM_SHUTDOWN;
    }
    if (state_->classes_.empty()) {
        return XCOM_NOT_FOUND;
    }
    if (state_->classes_.size() != 1) {
        return XCOM_AMBIGUOUS_CLASS;
    }
    entry = state_->classes_.begin()->second;
    return XCOM_OK;
}

/**
 * @brief Acquire the registration of a class ID before releasing the registry lock.
 * @param id Class UUID.
 * @param entry Receives the class registration on success.
 * @return XCOM_OK, XCOM_NOT_FOUND, or XCOM_SHUTDOWN.
 */
XComStatus Registry::Find(const Id& id, std::shared_ptr<Detail::ClassEntry>& entry) {
    const Detail::RegistryLock lock(state_->mutex_);
    return state_->stopped_ ? XCOM_SHUTDOWN : FindEntry(state_->classes_, id, entry);
}

/**
 * @brief Find a contract without allocating a lookup string.
 * @param contract Case-sensitive alias.
 * @param entry Receives the class registration on success.
 * @return XCOM_OK, XCOM_NOT_FOUND, or XCOM_SHUTDOWN.
 */
XComStatus Registry::Find(std::string_view contract, std::shared_ptr<Detail::ClassEntry>& entry) {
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
XComStatus Registry::Create(
    const std::shared_ptr<Detail::ClassEntry>& entry,
    const Id&                                  id,
    XComInterface&                             value,
    std::shared_ptr<Detail::ModuleImage>&      image) noexcept {
    const auto status = Detail::ValidateInterface(entry->create_(&id, &value), value);
    if (status == XCOM_OK) {
        image = entry->image_;
    }
    return status;
}

}  // namespace XOS::Xcom
