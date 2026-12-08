/**
 * @file worker-io.h
 * @brief Native descriptor readiness used by the shared protocol worker.
 */

#ifndef XOS_MEMBERLIST_BACKEND_WORKER_IO_H
#define XOS_MEMBERLIST_BACKEND_WORKER_IO_H

#include "../transport.h"

#include <utility>

namespace XOS::Memberlist::Detail {

/**
 * @brief Native socket handle and readiness interest, stored without platform types.
 */
using WaitHandle = std::pair<std::uintptr_t, short>;

/**
 * @brief Appends the socket descriptors of a built-in transport.
 * @param transport Serialized transport whose sockets are still owned.
 * @param handles Destination for readiness interests.
 * @return True when the transport supplied native wait handles.
 */
bool CollectWaitHandles(const Transport& transport, std::vector<WaitHandle>& handles);

/**
 * @brief Waits for readiness across a snapshot of native descriptors.
 * @param handles Socket descriptors pinned by their current transport owners.
 * @param timeout Maximum wait time.
 */
void WaitForNetwork(std::span<const WaitHandle> handles, std::chrono::milliseconds timeout);

}

#endif
