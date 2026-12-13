/**
 * @file thread-attributes.h
 * @brief Shared representation of native thread creation options.
 */

#ifndef MINIOS_USER_THREAD_ATTRIBUTES_H
#define MINIOS_USER_THREAD_ATTRIBUTES_H

#include "user/include/pthread.h"

namespace XOS::MiniOS::User::ThreadAttributes {

/*
 * Keep the original integer attribute representation and the detach state in bit zero.
 */
constexpr int kAttrDetached      = PTHREAD_CREATE_DETACHED;
constexpr int kAttrExplicit      = 1 << 1;
constexpr int kAttrRoundRobin    = 1 << 2;
constexpr int kAttrPriorityShift = 3;
constexpr int kAttrPriorityMask  = 0x7f << kAttrPriorityShift;
constexpr int kAttrMask = kAttrDetached | kAttrExplicit | kAttrRoundRobin | kAttrPriorityMask;

/**
 * @brief Checks an initialized, non-destroyed thread attribute object.
 * @param attributes Thread attributes to validate.
 * @return True when the object carries only supported flags and priority bits.
 */
inline bool HasThreadAttributes(const pthread_attr_t* attributes) noexcept {
    return attributes != nullptr && (*attributes & ~kAttrMask) == 0;
}

/**
 * @brief Reads the policy stored in a thread attribute value.
 * @param attributes Encoded thread attributes.
 * @return Ordinary or round-robin scheduling policy.
 */
inline int ThreadAttributePolicy(pthread_attr_t attributes) noexcept {
    return (attributes & kAttrRoundRobin) != 0 ? SCHED_RR : SCHED_OTHER;
}

}  // namespace XOS::MiniOS::User::ThreadAttributes

#endif
