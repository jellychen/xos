/**
 * @file unsupported.cc
 * @brief Supplies portable diagnostics for targets with no matching native backend.
 */

#include "platform.h"

namespace XOS::Dll::Detail {

#ifdef XOS_DLL_NO_NATIVE_LOADER

/**
 * @brief Report that the target build has no native loader.
 * @param path Library path, unused on this target.
 * @return UNSUPPORTED without inspecting the file.
 */
Result<void*> Open(std::filesystem::path& /* path */) {
    return Result<void*>::Failure(
        Error{ErrorCode::UNSUPPORTED, "Dynamic library loading is unavailable on this target"});
}

/**
 * @brief Implement the close operation on a target that never creates handles.
 * @param handle Unused handle.
 */
void Close(void* /* handle */) noexcept {
}

/**
 * @brief Report that symbol lookup is unavailable.
 * @param handle Unused handle.
 * @param symbol Unused lookup identity.
 * @return UNSUPPORTED.
 */
Result<void*> Find(void* /* handle */, const SymbolQuery& /* symbol */) {
    return Result<void*>::Failure(
        Error{ErrorCode::UNSUPPORTED, "Dynamic symbol lookup is unavailable on this target"});
}

#endif  // XOS_DLL_NO_NATIVE_LOADER

/**
 * @brief Report that loaded-image export enumeration is unavailable on this target.
 * @param handle Unused handle.
 * @return UNSUPPORTED.
 */
Result<std::vector<Export>> ReadExports(void* /* handle */) {
    return Result<std::vector<Export>>::Failure(
        Error{ErrorCode::UNSUPPORTED, "Dynamic export enumeration is unavailable on this target"});
}

}  // namespace XOS::Dll::Detail
