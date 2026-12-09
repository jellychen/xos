/**
 * @file interface-spec.h
 * @brief Defines the validated input consumed by the native interface generator.
 */

#ifndef XOS_XCOM_TOOLS_INTERFACE_SPEC_H
#define XOS_XCOM_TOOLS_INTERFACE_SPEC_H

#include "method.h"
#include "../id.h"

#include <filesystem>

namespace XOS::Xcom::Tools {

/**
 * @brief Owns the parsed declaration of one portable XCOM interface.
 */
struct InterfaceSpec {
    /**
     * @brief C++ scope using double-colon separators.
     */
    std::string scope_;

    /**
     * @brief Validated C++ class name.
     */
    std::string name_;

    /**
     * @brief Interface UUID independent of the module that implements it.
     */
    Id id_;

    /**
     * @brief Native methods in the order that defines the ABI.
     */
    std::vector<Method> methods_;
};

/**
 * @brief Read and validate one UTF-8 interface description.
 * @param source Path to a JSON-based XCOM interface declaration.
 * @return Owned interface metadata ready for rendering.
 * @throws std::exception If the file is unreadable or the declaration is invalid.
 */
[[nodiscard]] InterfaceSpec ReadSpec(const std::filesystem::path& source);

/**
 * @brief Generate or check the C and C++ headers for one interface.
 * @param source Interface declaration path and naming source for the generated headers.
 * @param destination Directory for both generated headers.
 * @param check Whether to verify the current pair without writing files.
 * @throws std::exception If validation, rendering or a filesystem operation fails.
 */
void Generate(
    const std::filesystem::path& source,
    const std::filesystem::path& destination,
    bool                         check);

}  // namespace XOS::Xcom::Tools

#endif  // XOS_XCOM_TOOLS_INTERFACE_SPEC_H
