/**
 * @file registry-state.h
 * @brief Defines the registry indexes and the state used to coordinate service creation.
 */

#ifndef XOS_XCOM_REGISTRY_STATE_H
#define XOS_XCOM_REGISTRY_STATE_H

#include "class-entry.h"

#include <map>
#include <unordered_map>

namespace XOS::Xcom::Detail {

/**
 * @brief Indexes factories by class UUID.
 */
using ClassIndex = std::map<Id, std::shared_ptr<ClassEntry>>;

/**
 * @brief Indexes contract aliases using views into their registration's owned metadata.
 */
using ContractIndex = std::unordered_map<std::string_view, std::shared_ptr<ClassEntry>>;

/**
 * @brief Indexes modules for efficient removal of all their classes.
 */
using ModuleIndex = std::map<Id, std::vector<std::shared_ptr<ClassEntry>>>;

/**
 * @brief Holds registry state under the registry lock.
 */
struct RegistryState {
#if XCOM_SINGLE_THREADED
    /**
     * @brief Placeholder for lock scopes on a target with a single thread.
     */
    int mutex_ = 0;
#else
    /**
     * @brief Guards the registry indexes and shutdown flag.
     */
    std::mutex mutex_;
#endif

    /**
     * @brief All classes addressable by their UUID.
     */
    ClassIndex classes_;

    /**
     * @brief All registered contract aliases.
     */
    ContractIndex contracts_;

    /**
     * @brief Classes owned by each registered module.
     */
    ModuleIndex modules_;

    /**
     * @brief True after Shutdown has disabled the registry.
     */
    bool stopped_ = false;
};

}  // namespace XOS::Xcom::Detail

#endif  // XOS_XCOM_REGISTRY_STATE_H
