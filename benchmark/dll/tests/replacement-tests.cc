/**
 * @file replacement-tests.cc
 * @brief Verifies export identity across atomic replacement of a loaded Mach-O file.
 */

#include "components/dll/library.h"

#include <algorithm>
#include <chrono>
#include <iostream>

namespace {

using XOS::Dll::Export;
using XOS::Dll::Library;

/**
 * @brief Check that a loaded image has the expected export and excludes the other image's name.
 * @param library Loaded library whose file has been replaced or unlinked.
 * @param expected Name belonging to this loaded image.
 * @param unexpected Name belonging to the other image.
 * @return True if enumeration preserved the image identity.
 */
bool CheckExports(const Library& library, std::string_view expected, std::string_view unexpected) {
    const auto exports = library.EnumerateExports();
    if (!exports) {
        std::cerr << exports.GetError().message_ << '\n';
        return false;
    }
    const auto& symbols = exports.GetValue();
    return std::ranges::find(symbols, expected, &Export::name_) != symbols.end() &&
           std::ranges::find(symbols, unexpected, &Export::name_) == symbols.end();
}

}  // namespace

/**
 * @brief Exercise the old and new images while their original pathname is replaced and removed.
 * @param argc Number of arguments including the program name.
 * @param argv Arguments with original dylib, replacement dylib and temporary directory paths.
 * @return Zero if each image retains its own symbols.
 */
int main(int argc, char** argv) {
    if (argc != 4) {
        return 1;
    }
    const auto active = std::filesystem::path(argv[3]) / "loaded image.dylib";
    const auto staged = std::filesystem::path(argv[3]) / "replacement.dylib";
    std::filesystem::copy_file(argv[1], active);
    std::filesystem::copy_file(argv[2], staged);

    auto original = Library::Load(active);
    if (!original) {
        std::cerr << original.GetError().message_ << '\n';
        return 1;
    }
    const auto originalExports = original.GetValue().GetExportSnapshot();
    if (!originalExports) {
        std::cerr << originalExports.GetError().message_ << '\n';
        return 1;
    }

    // Publish the new file atomically while the original image remains live.
    std::filesystem::rename(staged, active);
    auto replacement = Library::Load(active);
    if (!replacement) {
        std::cerr << replacement.GetError().message_ << '\n';
        return 1;
    }
    std::filesystem::remove(active);

    if (!CheckExports(original.GetValue(), "DllAdd", "DllReplacement") ||
        !CheckExports(replacement.GetValue(), "DllReplacement", "DllAdd")) {
        std::cerr << "Each loaded image must retain its own exports\n";
        return 1;
    }
    const auto cached = original.GetValue().GetExportSnapshot();
    if (!cached || cached.GetValue() != originalExports.GetValue()) {
        std::cerr << "Renaming or removing the path invalidated the cached metadata\n";
        return 1;
    }

    // Touch the pinned inode without modifying pages that dyld may still be using.
    std::filesystem::copy_file(argv[1], active);
    auto modified = Library::Load(active);
    if (!modified || !modified.GetValue().GetExportSnapshot()) {
        std::cerr << "Could not cache exports before changing file metadata\n";
        return 1;
    }
    const auto writeTime = std::filesystem::last_write_time(active);
    std::filesystem::last_write_time(active, writeTime - std::chrono::hours(1));
    const auto stale = modified.GetValue().GetExportSnapshot();
    if (stale || stale.GetError().code_ != XOS::Dll::ErrorCode::FAILED) {
        std::cerr << "Accepted cached exports after the pinned file changed\n";
        return 1;
    }
    const auto add      = original.GetValue().GetFunction<int (*)(int, int)>("DllAdd");
    const auto identify = replacement.GetValue().GetFunction<int (*)()>("DllReplacement");
    return add && add.GetValue()(20, 22) == 42 && identify && identify.GetValue()() == 97 ? 0 : 1;
}
