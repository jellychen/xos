/**
 * @file paths.h
 * @brief Shares path checks and temporary storage between the packager and installer.
 */

#ifndef XOS_SETUPMAN_PATHS_H
#define XOS_SETUPMAN_PATHS_H

#include <filesystem>
#include <string>
#include <string_view>

namespace XOS::SetupMan::Detail {

namespace fs = std::filesystem;

/**
 * @brief Decode a UTF-8 configuration value into a native path.
 * @param value Text borrowed during conversion.
 * @return Owned native path.
 * @throws std::exception On invalid encoding or allocation failure.
 */
[[nodiscard]] fs::path Path(std::string_view value);

/**
 * @brief Encode a native path with portable separators.
 * @param path Local path.
 * @return Owned UTF-8 name.
 * @throws std::exception On conversion failure.
 */
[[nodiscard]] std::string Utf8(const fs::path& path);

/**
 * @brief Reject an invalid input or failed operation.
 * @param condition Required invariant.
 * @param message Diagnostic copied on failure.
 * @throws std::runtime_error When the invariant is false.
 */
void Require(bool condition, std::string_view message);

/**
 * @brief Check each relative path component before writing a package or extracting a file.
 * @param name UTF-8 archive path using forward slashes.
 * @param windows Apply Windows device and stream restrictions.
 * @throws std::runtime_error For invalid, absolute or traversing names.
 */
void CheckRelative(std::string_view name, bool windows);

/**
 * @brief Own a fresh sibling directory for one build or installation attempt.
 * @details A successful caller moves its result out before destruction.
 */
class Workspace final {
public:

    /**
     * @brief Reserve a unique directory below the supplied parent.
     * @param parent Existing or creatable directory on the destination volume.
     * @throws std::exception If no directory can be reserved.
     */
    explicit Workspace(const fs::path& parent);

    /**
     * @brief Remove only the files still owned by this workspace.
     */
    ~Workspace();

    /**
     * @brief Keep cleanup responsibility with the original instance.
     * @param other Workspace that cannot be copied.
     */
    Workspace(const Workspace& other) = delete;

    /**
     * @brief Prevent replacing a live directory owner.
     * @param other Workspace that cannot be assigned.
     * @return Assignment is unavailable.
     */
    Workspace& operator=(const Workspace& other) = delete;

    /**
     * @brief Borrow the reserved directory.
     * @return Path valid for this workspace's lifetime.
     */
    [[nodiscard]] const fs::path& Root() const noexcept;

private:

    /**
     * @brief Directory exclusively created by the constructor.
     */
    fs::path root_;
};

}

#endif
