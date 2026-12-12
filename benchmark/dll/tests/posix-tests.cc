/**
 * @file posix-tests.cc
 * @brief Verify a working POSIX loader without an export reader.
 */

#include "components/dll/library.h"
#include "fixture-api.h"

#include <iostream>

namespace {

using XOS::Dll::ErrorCode;
using XOS::Dll::Library;

template <class T>
bool HasError(const XOS::Dll::Result<T>& result, ErrorCode code) {
    return !result && result.GetError().code_ == code;
}

}  // namespace

int main(int argc, char** argv) {
    if (argc != 2 || !XOS::Dll::SupportsDynamicLoading() ||
        XOS::Dll::IsCurrentSystemSupported() != XOS::SystemSupport::PARTIALLY_SUPPORTED ||
        !HasError(Library::Load({}), ErrorCode::FAILED)) {
        std::cerr << "Expected a POSIX loader without export enumeration\n";
        return 1;
    }

    auto loaded = Library::Load(argv[1]);
    if (!loaded) {
        std::cerr << loaded.GetError().message_ << '\n';
        return 1;
    }
    auto& library = loaded.GetValue();
    const auto add = library.PinFunction<int (*)(int, int)>("DllAdd");
    const auto object = library.CreateObject<FixtureObject>("DllCreate", "DllDestroy");
    const XOS::Dll::Export ordinal{"", 17, {}};
    if (!add || !object || !HasError(library.GetAddress("DllMissing"), ErrorCode::FAILED) ||
        !HasError(library.GetAddress(ordinal), ErrorCode::UNSUPPORTED) ||
        !HasError(library.GetExportSnapshot(), ErrorCode::UNSUPPORTED) ||
        !HasError(library.EnumerateExports(), ErrorCode::UNSUPPORTED)) {
        std::cerr << "POSIX lookup or enumeration returned an unexpected result\n";
        return 1;
    }
    library.Unload();
    if (library.IsLoaded() || add.GetValue().get()(20, 22) != 42 ||
        object.GetValue()->GetValue() != 73 ||
        !HasError(library.GetAddress("DllAdd"), ErrorCode::FAILED) ||
        !HasError(library.GetExportSnapshot(), ErrorCode::UNSUPPORTED)) {
        std::cerr << "Unexpected state after unloading the fixture\n";
        return 1;
    }
    return 0;
}
