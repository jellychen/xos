/**
 * @file files.cc
 * @brief Scans platform font trees without opening unrelated files.
 */

#include "files.h"

#include <system_error>

namespace XOS::SystemFonts::Detail {

/**
 * @brief Adds regular files with an OpenType or TrueType suffix.
 * @param files Sorted candidate paths retained by the caller.
 * @param root Absolute search root, ignored when unavailable.
 * @throws std::bad_alloc If traversal or path storage runs out of memory.
 */
void Scan(Files& files, const std::filesystem::path& root) {
    if (!root.is_absolute()) {
        return;
    }

    /*
     * Sandboxes can expose a directory but deny access to some of its descendants.
     * The default symlink policy prevents cycles through nested directory links.
     */
    namespace fs = std::filesystem;
    std::error_code                  error;
    fs::recursive_directory_iterator entry(
        root, fs::directory_options::skip_permission_denied, error);
    for (; entry != fs::recursive_directory_iterator(); entry.increment(error)) {
        /*
         * Compare native code units so unrelated non-ASCII filenames need no conversion.
         */
        const auto suffix = entry->path().extension().native();
        if (suffix.size() != 4 || suffix[0] != '.') {
            continue;
        }

        /*
         * The four supported suffixes use a TrueType or OpenType prefix and a file
         * or collection marker. Comparing code units also works with wide Windows paths.
         */
        const auto first  = suffix[1];
        const auto middle = suffix[2];
        const auto last   = suffix[3];
        if ((first == 't' || first == 'T' || first == 'o' || first == 'O') &&
            (middle == 't' || middle == 'T') &&
            (last == 'f' || last == 'F' || last == 'c' || last == 'C') &&
            entry->is_regular_file(error)) {
            files.insert(entry->path());
        }
    }
}

}
