/**
 * @file export.h
 * @brief Describes entries in a dynamic library's native export table.
 */

#ifndef XOS_DLL_EXPORT_H
#define XOS_DLL_EXPORT_H

#include <cstdint>
#include <optional>
#include <string>

namespace XOS::Dll {

/**
 * @brief Classifies an export from the metadata available in its image.
 */
enum class ExportKind {
    /**
     * @brief Entry point in code or a function resolver.
     */
    FUNCTION,

    /**
     * @brief Data, including thread-local data.
     */
    DATA,

    /**
     * @brief Entry without enough metadata to determine its type, such as a forwarder.
     */
    UNKNOWN,
};

/**
 * @brief Owns the lookup identity of an exported symbol independently of the library.
 */
struct Export {
    /**
     * @brief Loader spelling of the name, including any C++ mangling.
     * @details Empty for an ordinal-only PE export.
     */
    std::string name_;

    /**
     * @brief PE ordinal, present for named and ordinal-only PE exports.
     */
    std::optional<std::uint32_t> ordinal_;

    /**
     * @brief ELF symbol version, empty for an unversioned export.
     */
    std::string version_;

    /**
     * @brief Kind indicated by the image metadata.
     */
    ExportKind kind_ = ExportKind::UNKNOWN;

    /**
     * @brief Whether name-only lookup selects this version; true for unversioned exports.
     */
    bool is_default_version_ = true;
};

}  // namespace XOS::Dll

#endif  // XOS_DLL_EXPORT_H
