/**
 * @file message-queue.h
 * @brief Named queue dispatch and scheduler hooks shared by the native kernels.
 */

#ifndef MINIOS_PROCESS_MESSAGE_QUEUE_H
#define MINIOS_PROCESS_MESSAGE_QUEUE_H

#include "abi/syscall.h"
#include "process/descriptor.h"

#include <stddef.h>

namespace XOS::MiniOS::Detail {

#if MINIOS_MODULE_mqueue

struct NamedObject;
#if defined(MINIOS_FOREGROUND_USER)
class DescriptorTable;
using MessageOwner  = DescriptorTable;
using MessageCaller = DescriptorTable;

/**
 * @brief Parks a foreground sender or receiver until readiness or expiry.
 * @param receiver Queue identity for a blocked receive, null for a blocked send.
 * @param timeout Optional user address of an absolute realtime deadline.
 * @return Zero when parked or a negative error.
 */
[[nodiscard]] int WaitForMessage(const NamedObject* receiver, uintptr_t timeout) noexcept;

/**
 * @brief Queries the receivers currently parked on the queue.
 * @param queue Queue whose empty-to-nonempty transition is being published.
 * @return True when a receiver takes precedence over notification.
 */
[[nodiscard]] bool HasMessageReceiver(const NamedObject& queue) noexcept;

/**
 * @brief Triggers another descriptor scan after an arrival, removal or close.
 */
void WakeMessageWaiters() noexcept;

#else
struct Thread;
struct WaitQueue;
using MessageOwner  = Process;
using MessageCaller = Thread;

/**
 * @brief Retrieves the scheduler queue for a blocked operation.
 * @param description Retained message queue description.
 * @return Wait list shared across independent opens.
 */
[[nodiscard]] WaitQueue& MessageWaiters(OpenDescription& description) noexcept;

/**
 * @brief Removes the names in one destroyed mount namespace.
 * @param root Identifier of the namespace being reclaimed.
 */
void RemoveMessageQueues(unsigned root) noexcept;
#endif

/**
 * @brief Queues an asynchronous one-shot arrival signal.
 * @param sender Caller publishing the first message.
 * @param owner Process that registered the notification.
 * @param number Validated signal number.
 * @param value Native signal payload.
 */
void SignalMessageArrival(
    MessageCaller& sender,
    MessageOwner&  owner,
    unsigned       number,
    uintptr_t      value) noexcept;

/**
 * @brief Handles one native queue request while its descriptor table is stable.
 * @param caller Calling thread or active foreground descriptor table.
 * @param call Queue syscall selector.
 * @param args Five native register values, copied before dispatch on small ports.
 * @return Nonnegative result, scheduler wait marker or negative errno.
 */
[[nodiscard]] intptr_t
DispatchMessages(MessageCaller& caller, Abi::Syscall call, const uintptr_t* args) noexcept;

/**
 * @brief Queries occupancy and capacity without removing data.
 * @param description Live message queue description.
 * @return Poll bits for available records and free slots.
 */
[[nodiscard]] uint16_t MessageEvents(const OpenDescription& description) noexcept;

/**
 * @brief Detaches a registration before its descriptor can be reused.
 * @param process Process or table dropping this descriptor.
 * @param fd Descriptor being removed.
 * @param file Live queue description.
 */
void CloseMessageDescriptor(MessageOwner& process, unsigned fd, OpenDescription& file) noexcept;
#endif

}  // namespace XOS::MiniOS::Detail

#endif
