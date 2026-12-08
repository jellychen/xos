/**
 * @file worker.h
 * @brief Lazy shared asynchronous worker registration.
 */

#ifndef XOS_MEMBERLIST_WORKER_H
#define XOS_MEMBERLIST_WORKER_H

#include <system_error>

namespace XOS::Memberlist::Detail {

class Engine;
class Worker;

/**
 * @brief Registers a node and starts the common worker if this is its first use.
 * @param engine Node to poll when it has pending I/O or deadlines.
 * @return Worker startup result.
 */
std::error_code AttachWorker(Engine& engine);

/**
 * @brief Removes a node from the worker before its engine can be destroyed.
 * @param engine Previously registered engine.
 */
void DetachWorker(Engine& engine);

/**
 * @brief Wakes the worker attached to a node with new work.
 * @param engine Engine whose mutex is held by the caller.
 */
void NotifyWorker(const Engine& engine) noexcept;

}

#endif
