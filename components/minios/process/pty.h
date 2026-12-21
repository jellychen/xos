/**
 * @file pty.h
 * @brief Unix98 pseudoterminal devices for independent user sessions.
 */

#ifndef MINIOS_PROCESS_PTY_H
#define MINIOS_PROCESS_PTY_H

#include "abi/file.h"
#include "process/io-vector.h"

#include <stdint.h>

namespace XOS::MiniOS::Detail {

struct OpenDescription;
struct Process;
struct Thread;

/**
 * @brief Looks up a live pseudoterminal without opening the device.
 * @param session Session used by the controlling terminal alias.
 * @param path Absolute device path.
 * @param output Metadata for the resolved endpoint.
 * @return One for a live device, zero for unrelated paths or a negative error.
 */
[[nodiscard]] int
InspectPtyDevice(unsigned session, const char* path, Abi::FileInfo& output) noexcept;

/**
 * @brief Returns stable device numbers and permissions for one open endpoint.
 * @param file Live master or slave description.
 * @return Metadata for this endpoint.
 */
[[nodiscard]] Abi::FileInfo DescribePty(const OpenDescription& file) noexcept;

/**
 * @brief Opens a Unix98 pseudoterminal device or reports an unrelated path.
 * @param process Descriptor owner.
 * @param path Absolute candidate path.
 * @param flags Open flags.
 * @param result Descriptor or negative error for a recognized path.
 * @return True for a recognized device path.
 */
bool OpenPtyDevice(Process& process, const char* path, unsigned flags, int& result) noexcept;

/**
 * @brief Transfers data through a master or slave descriptor.
 * @param thread Calling thread and user address space.
 * @param args Descriptor number, user buffer and byte count.
 * @param reading True for read, false for write.
 * @param vectors Optional scatter destinations for a terminal read.
 * @param entries Number of scatter destinations, zero for scalar I/O.
 * @return Byte count, negative error or I/O wait marker.
 */
[[nodiscard]] int64_t TransferPty(
    Thread&          thread,
    const uint64_t*  args,
    bool             reading,
    const IoVectors* vectors = nullptr,
    unsigned         entries = 0) noexcept;

/**
 * @brief Returns pending read, write and hangup events for a pseudoterminal descriptor.
 * @param description Master or slave open description.
 * @return Poll event bits.
 */
[[nodiscard]] uint16_t PtyEvents(const OpenDescription& description) noexcept;

/**
 * @brief Handles pseudoterminal and shared line ioctls.
 * @param thread Calling thread.
 * @param description Pseudoterminal open description.
 * @param request Terminal ioctl number.
 * @param value User pointer or immediate value.
 * @return Ioctl result, negative error or I/O wait marker.
 */
[[nodiscard]] int64_t ControlPty(
    Thread&                thread,
    const OpenDescription& description,
    uint64_t               request,
    uintptr_t              value) noexcept;

/**
 * @brief Releases the controlling pseudoterminal when its session leader exits.
 * @param leader Exiting process ID.
 */
void ReleasePtySession(unsigned leader) noexcept;

}  // namespace XOS::MiniOS::Detail

#endif
