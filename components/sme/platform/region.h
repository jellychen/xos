/**
 * @file region.h
 * @brief Separate process-shared mappings and kernel leases from message delivery.
 */

#ifndef XOS_SME_PLATFORM_REGION_H
#define XOS_SME_PLATFORM_REGION_H

#include "../types.h"
#include "target.h"

#include <string>
#include <string_view>
#if defined(XOS_SME_POSIX) || defined(XOS_SME_WINDOWS)
#include <filesystem>
#endif

namespace XOS::Sme::Detail {

/**
 * @brief Own one mapped view, a registration lock and a crash-released port lease.
 * @details Serialize administration locally before taking the kernel lock on this object.
 */
class Region final {
public:

    /**
     * @brief Start with no open resources.
     */
    Region() = default;

    /**
     * @brief Prevent duplicate ownership.
     */
    Region(const Region&) = delete;

    /**
     * @brief Prevent assignment of native resources.
     * @return Unavailable.
     */
    Region& operator=(const Region&) = delete;

    /**
     * @brief Release native resources including any remaining locks.
     */
    ~Region();

#if defined(XOS_SME_POSIX) || defined(XOS_SME_WINDOWS)
    /**
     * @brief Locate the private service namespace shared by open and discovery.
     * @param directory Optional application-owned base directory.
     * @return Absolute native directory or a permission or filesystem error.
     * @throws std::bad_alloc If the path cannot be allocated.
     */
    [[nodiscard]] static Result<std::filesystem::path> Directory(const std::string& directory);
#endif

    /**
     * @brief Open a private backing object and acquire its administrative lock.
     * @param directory Existing private parent, or empty to select the local default.
     * @param leaf Encoded service name.
     * @param create Allow creating a missing service.
     * @return Native status or success with the administrative lock held.
     * @throws std::bad_alloc If path construction fails.
     */
    [[nodiscard]] std::error_code
    Open(const std::string& directory, const std::string& leaf, bool create);

    /**
     * @brief Map the complete service or a control prefix while locked.
     * @param length Byte extent, including control storage.
     * @param initialize Reserve and resize an unused service.
     * @return An error or success with the new mapping installed.
     */
    [[nodiscard]] std::error_code Map(std::size_t length, bool initialize) noexcept;

    /**
     * @brief Serialize service admission and recovery across processes.
     * @return Native lock status.
     */
    [[nodiscard]] std::error_code Lock() noexcept;

    /**
     * @brief End an administrative transaction.
     */
    void Unlock() noexcept;

    /**
     * @brief Wait while a shared sequence is unchanged. Callers always recheck their predicate.
     * @param epoch Shared notification word.
     * @param expected Snapshot observed before releasing the guard.
     * @param budget Positive relative budget for one sleep.
     */
    void Wait(std::uint32_t& epoch, std::uint32_t expected, Timeout budget) noexcept;

    /**
     * @brief Wake processes waiting on a shared sequence.
     * @param epoch Shared notification word updated before this call.
     */
    void Wake(std::uint32_t& epoch) noexcept;

    /**
     * @brief Check a kernel lease while administratively locked.
     * @param index Port index to query.
     * @return True if held or liveness cannot safely be determined.
     */
    [[nodiscard]] bool IsAlive(std::uint32_t index) const noexcept;

    /**
     * @brief Reserve a crash-released lease while administratively locked.
     * @param index Vacant port index.
     * @return Kernel lease status.
     */
    [[nodiscard]] std::error_code Claim(std::uint32_t index) noexcept;

    /**
     * @brief Remove a retired port lease under the administrative lock.
     * @param index Retired port index.
     */
    void Drop(std::uint32_t index) noexcept;

    /**
     * @brief Retire an unoccupied service name while administratively locked.
     */
    void Remove() noexcept;

    /**
     * @brief Borrow the mapped base.
     * @return Address valid until remapping or destruction.
     */
    [[nodiscard]] void* Data() const noexcept {
        return data_;
    }

    /**
     * @brief Query the backing extent captured during Open.
     * @return Number of available bytes.
     */
    [[nodiscard]] std::uint64_t Length() const noexcept {
        return length_;
    }

private:

    /**
     * @brief Current shared mapping.
     */
    void* data_ = nullptr;

    /**
     * @brief Backing length in bytes.
     */
    std::uint64_t length_ = 0;
#if defined(XOS_SME_POSIX)

    /**
     * @brief Current mapped length in bytes.
     */
    std::size_t mapped_ = 0;

    /**
     * @brief Descriptor holding the administrative flock.
     */
    int file_ = -1;

    /**
     * @brief Separate port lease descriptor, never inherited across exec.
     */
    int lease_ = -1;

    /**
     * @brief Private service path.
     */
    std::filesystem::path path_;

    /**
     * @brief Precomputed lease names for allocation-free recovery.
     */
    std::filesystem::path leases_[kMaxPorts];
#elif defined(XOS_SME_WINDOWS)

    /**
     * @brief Backing file handle used for byte-range locks.
     */
    void* file_ = nullptr;

    /**
     * @brief Process-shared manual-reset event bound to this exact backing file.
     */
    void* event_ = nullptr;

    /**
     * @brief Service filename within the application directory.
     */
    std::filesystem::path path_;
#endif
};

}  // namespace XOS::Sme::Detail

#endif  // XOS_SME_PLATFORM_REGION_H
