/**
 * @file socket-diagnostics.h
 * @brief Reads bound TCP socket identities omitted by the procfs socket tables.
 */

#ifndef NXR_OS_BACKEND_LINUX_SOCKET_DIAGNOSTICS_H
#define NXR_OS_BACKEND_LINUX_SOCKET_DIAGNOSTICS_H

#include <cstdint>
#include <unordered_set>

namespace XOS::OS::Detail {

/**
 * @brief Add TCP socket inodes for the requested bound port using Linux socket diagnostics.
 * @param port Local port in host byte order.
 * @param inodes Positive socket inodes observed before completion or failure.
 * @return True if the diagnostic socket returned a complete reply for both IP families.
 */
bool ReadBoundTcpInodes(std::uint16_t port, std::unordered_set<std::uint64_t>& inodes);

}  // namespace XOS::OS::Detail

#endif  // NXR_OS_BACKEND_LINUX_SOCKET_DIAGNOSTICS_H
