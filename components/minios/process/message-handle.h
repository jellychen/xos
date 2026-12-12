/**
 * @file message-handle.h
 * @brief Status flags and readiness subscriptions for one mq_open.
 */
#ifndef MINIOS_PROCESS_MESSAGE_HANDLE_H
#define MINIOS_PROCESS_MESSAGE_HANDLE_H

#include "process/descriptor.h"

namespace XOS::MiniOS::Detail {

struct NamedObject;

/** @brief Duplicated descriptors share a handle. Independent opens have separate status flags. */
struct MessageHandle : OpenDescription {
    NamedObject* owner_;
    MessageHandle* next_;
};

}  // namespace XOS::MiniOS::Detail
#endif
