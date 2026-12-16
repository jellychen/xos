/**
 * @file mac-fuse.cc
 * @brief Load macFUSE from system installation paths without a mandatory load command.
 */

#include "mac-fuse.h"

#include <dlfcn.h>

namespace XOS::Strata::Platform {

namespace {

/**
 * @brief Resolve the versioned API as a unit before invoking any mount operation.
 * @return An empty table when no compatible library is installed.
 */
MacFuse LoadLibrary() noexcept {
    constexpr const char* kInstallations[] = {
        "/usr/local/lib/libfuse.2.dylib",
        "/usr/local/lib/libfuse.dylib",
        "/usr/local/lib/libmacfuse.2.dylib",
        "/Library/Filesystems/macfuse.fs/Contents/Frameworks/libfuse.2.dylib"};
    for (const auto* path : kInstallations) {
        auto* handle = dlopen(path, RTLD_NOW | RTLD_LOCAL | RTLD_FIRST);
        if (!handle) {
            continue;
        }
        const auto version =
            reinterpret_cast<decltype(&::fuse_version)>(dlsym(handle, "fuse_version"));
        MacFuse api;
        api.context_ = reinterpret_cast<decltype(api.context_)>(dlsym(handle, "fuse_get_context"));
        api.mount_   = reinterpret_cast<decltype(api.mount_)>(dlsym(handle, "fuse_mount"));
        api.create_  = reinterpret_cast<decltype(api.create_)>(dlsym(handle, "fuse_new"));
        api.loop_    = reinterpret_cast<decltype(api.loop_)>(dlsym(handle, "fuse_loop"));
        api.unmount_ = reinterpret_cast<decltype(api.unmount_)>(dlsym(handle, "fuse_unmount"));
        api.destroy_ = reinterpret_cast<decltype(api.destroy_)>(dlsym(handle, "fuse_destroy"));
        api.free_    = reinterpret_cast<decltype(api.free_)>(dlsym(handle, "fuse_opt_free_args"));
        if (version && version() == FUSE_VERSION && api.context_ && api.mount_ && api.create_ &&
            api.loop_ && api.unmount_ && api.destroy_ && api.free_) {
            /*
             * Successful loads stay resident. Other mounts and their workers
             * can keep calling this table after any particular unmount.
             */
            return api;
        }
        dlclose(handle);
    }
    return {};
}

}

/**
 * @brief Publish the resolved ABI once to all callback threads.
 * @return Immutable dispatch table.
 */
const MacFuse& MacFuse::Library() noexcept {
    static const auto library = LoadLibrary();
    return library;
}

}
