/**
 * @file unsupported-tests.cc
 * @brief Verifies the stable status returned by a build without a native loader.
 */

#include "components/dll/library.h"

#include <iostream>

namespace {

/**
 * @brief Check one request for the portable unsupported status.
 * @tparam T Expected success payload.
 * @param result Request result.
 * @param operation Name to report on failure.
 * @return True if the request failed with UNSUPPORTED.
 */
template <class T>
bool IsUnsupported(const XOS::Dll::Result<T>& result, std::string_view operation) {
    if (result || result.GetError().code_ != XOS::Dll::ErrorCode::UNSUPPORTED) {
        std::cerr << operation << " did not return UNSUPPORTED\n";
        return false;
    }
    return true;
}

}  // namespace

/**
 * @brief Check that unsupported operations report capability before input or library state.
 * @return Zero when all requests produce the portable unsupported status.
 */
int main() {
    const XOS::Dll::Library library;
    if (XOS::Dll::SupportsDynamicLoading() || library.IsLoaded() ||
        XOS::Dll::IsCurrentSystemSupported() != XOS::SystemSupport::UNSUPPORTED) {
        std::cerr << "The no-loader build advertised system support\n";
        return 1;
    }
    const bool allUnsupported =
        IsUnsupported(XOS::Dll::Library::Load("no-such-library.dll"), "Load missing file") &&
        IsUnsupported(XOS::Dll::Library::Load({}), "Load empty path") &&
        IsUnsupported(library.EnumerateExports(), "Enumerate exports") &&
        IsUnsupported(library.GetExportSnapshot(), "Get export snapshot") &&
        IsUnsupported(library.GetAddress(std::string_view{}), "Resolve an empty name") &&
        IsUnsupported(library.GetAddress(XOS::Dll::Export{}), "Resolve an export record") &&
        IsUnsupported(library.GetFunction<void (*)()>("Run"), "Resolve a function") &&
        IsUnsupported(library.PinFunction<void (*)()>("Run"), "Pin a function") &&
        IsUnsupported(library.CreateObject<int>("Create", "Destroy"), "Create a plugin object");
    return allUnsupported ? 0 : 1;
}
