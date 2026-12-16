/**
 * @file region.cc
 * @brief Implement portable mapping and port lifetime management.
 */

#include "../target.h"

#if !defined(XOS_SME_POSIX) && !defined(XOS_SME_WINDOWS)
#include "../region.h"

namespace XOS::Sme::Detail {

/**
 * @brief Release native resources including any remaining locks.
 */
Region::~Region() = default;

/**
 * @brief Open a private backing object and acquire its administrative lock.
 * @param directory Existing private parent, or empty to select the local default.
 * @param leaf Encoded service name.
 * @param create Allow creating a missing service.
 * @return Native status or success with the administrative lock held.
 * @throws std::bad_alloc If path construction fails.
 */
std::error_code Region::Open(const std::string& directory, const std::string& leaf, bool create) {
    static_cast<void>(directory);
    static_cast<void>(leaf);
    static_cast<void>(create);
    return std::make_error_code(std::errc::operation_not_supported);
}

/**
 * @brief Map the complete service or a control prefix while locked.
 * @param length Byte extent, including control storage.
 * @param initialize Reserve and resize an unused service.
 * @return An error or success with the new mapping installed.
 */
std::error_code Region::Map(std::size_t length, bool initialize) noexcept {
    static_cast<void>(length);
    static_cast<void>(initialize);
    return std::make_error_code(std::errc::operation_not_supported);
}

/**
 * @brief Serialize service admission and recovery across processes.
 * @return Native lock status.
 */
std::error_code Region::Lock() noexcept {
    return std::make_error_code(std::errc::operation_not_supported);
}

/**
 * @brief End an administrative transaction.
 */
void Region::Unlock() noexcept {
}

/**
 * @brief Check a kernel lease while administratively locked.
 * @param index Port index to query.
 * @return True if held or liveness cannot safely be determined.
 */
bool Region::IsAlive(std::uint32_t index) const noexcept {
    static_cast<void>(index);
    return false;
}

/**
 * @brief Reserve a crash-released lease while administratively locked.
 * @param index Vacant port index.
 * @return Kernel lease status.
 */
std::error_code Region::Claim(std::uint32_t index) noexcept {
    static_cast<void>(index);
    return std::make_error_code(std::errc::operation_not_supported);
}

/**
 * @brief Remove a retired port lease under the administrative lock.
 * @param index Retired port index.
 */
void Region::Drop(std::uint32_t index) noexcept {
    static_cast<void>(index);
}

/**
 * @brief Retire an unoccupied service name while administratively locked.
 */
void Region::Remove() noexcept {
}

}  // namespace XOS::Sme::Detail
#endif
