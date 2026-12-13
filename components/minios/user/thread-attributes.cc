/**
 * @file thread-attributes.cc
 * @brief Native thread identity comparison and attribute accessors.
 */

#include "user/thread-attributes.h"

#include "abi/scheduler.h"
#include "user/include/errno.h"

using XOS::MiniOS::Abi::IsSchedulingPolicy;
using XOS::MiniOS::Abi::IsSchedulingPriority;
using namespace XOS::MiniOS::User::ThreadAttributes;

/**
 * @brief Compares thread IDs from the native runtime.
 * @param first First thread identity.
 * @param second Second thread identity.
 * @return Nonzero for equal IDs.
 */
extern "C" int pthread_equal(pthread_t first, pthread_t second) noexcept {
    return first == second;
}

/**
 * @brief Initializes default, joinable thread attributes.
 * @param attributes Writable attributes.
 * @return Zero or a positive error number.
 */
extern "C" int pthread_attr_init(pthread_attr_t* attributes) noexcept {
    if (attributes == nullptr) {
        return EINVAL;
    }
    *attributes = PTHREAD_CREATE_JOINABLE;
    return 0;
}

/**
 * @brief Destroys the thread attribute object.
 * @param attributes Initialized attributes.
 * @return Zero or a positive error number.
 */
extern "C" int pthread_attr_destroy(pthread_attr_t* attributes) noexcept {
    if (attributes == nullptr) {
        return EINVAL;
    }
    *attributes = -1;
    return 0;
}

/**
 * @brief Reads the detach state selected for new threads.
 * @param attributes Initialized attributes.
 * @param state Receives the selected state.
 * @return Zero or a positive error number.
 */
extern "C" int pthread_attr_getdetachstate(const pthread_attr_t* attributes, int* state) noexcept {
    if (!HasThreadAttributes(attributes) || state == nullptr) {
        return EINVAL;
    }
    *state = *attributes & kAttrDetached;
    return 0;
}

/**
 * @brief Selects whether new threads are joinable or detached.
 * @param attributes Initialized attributes.
 * @param state Requested detach state.
 * @return Zero or a positive error number.
 */
extern "C" int pthread_attr_setdetachstate(pthread_attr_t* attributes, int state) noexcept {
    if (!HasThreadAttributes(attributes) ||
        (state != PTHREAD_CREATE_JOINABLE && state != PTHREAD_CREATE_DETACHED)) {
        return EINVAL;
    }
    *attributes = (*attributes & ~kAttrDetached) | state;
    return 0;
}

/**
 * @brief Reads the scheduling inheritance mode.
 * @param attributes Initialized thread attributes.
 * @param mode Receives the stored mode.
 * @return Zero or a positive error number.
 */
extern "C" int pthread_attr_getinheritsched(const pthread_attr_t* attributes, int* mode) noexcept {
    if (!HasThreadAttributes(attributes) || mode == nullptr) {
        return EINVAL;
    }
    *mode = (*attributes & kAttrExplicit) != 0 ? PTHREAD_EXPLICIT_SCHED : PTHREAD_INHERIT_SCHED;
    return 0;
}

/**
 * @brief Selects the scheduling inheritance mode.
 * @param attributes Initialized thread attributes.
 * @param mode Requested inheritance mode.
 * @return Zero or a positive error number.
 */
extern "C" int pthread_attr_setinheritsched(pthread_attr_t* attributes, int mode) noexcept {
    if (!HasThreadAttributes(attributes) ||
        (mode != PTHREAD_INHERIT_SCHED && mode != PTHREAD_EXPLICIT_SCHED)) {
        return EINVAL;
    }
    *attributes =
        (*attributes & ~kAttrExplicit) | (mode == PTHREAD_EXPLICIT_SCHED ? kAttrExplicit : 0);
    return 0;
}

/**
 * @brief Returns the policy stored for explicit scheduling.
 * @param attributes Initialized thread attributes.
 * @param policy Receives the stored policy.
 * @return Zero or a positive error number.
 */
extern "C" int pthread_attr_getschedpolicy(const pthread_attr_t* attributes, int* policy) noexcept {
    if (!HasThreadAttributes(attributes) || policy == nullptr) {
        return EINVAL;
    }
    *policy = ThreadAttributePolicy(*attributes);
    return 0;
}

/**
 * @brief Stores a supported scheduling policy.
 * @param attributes Initialized thread attributes.
 * @param policy Requested scheduling policy.
 * @return Zero or a positive error number.
 */
extern "C" int pthread_attr_setschedpolicy(pthread_attr_t* attributes, int policy) noexcept {
    if (!HasThreadAttributes(attributes) || !IsSchedulingPolicy(policy)) {
        return EINVAL;
    }
    *attributes = (*attributes & ~kAttrRoundRobin) | (policy == SCHED_RR ? kAttrRoundRobin : 0);
    return 0;
}

/**
 * @brief Returns the stored priority for explicit scheduling.
 * @param attributes Initialized thread attributes.
 * @param parameters Receives the stored priority.
 * @return Zero or a positive error number.
 */
extern "C" int pthread_attr_getschedparam(
    const pthread_attr_t* attributes,
    sched_param*          parameters) noexcept {
    if (!HasThreadAttributes(attributes) || parameters == nullptr) {
        return EINVAL;
    }

    parameters->sched_priority = (*attributes & kAttrPriorityMask) >> kAttrPriorityShift;
    return 0;
}

/**
 * @brief Stores a priority in the range of the attribute object's policy.
 * @param attributes Initialized thread attributes.
 * @param parameters Requested priority.
 * @return Zero or a positive error number.
 */
extern "C" int pthread_attr_setschedparam(
    pthread_attr_t*    attributes,
    const sched_param* parameters) noexcept {
    if (!HasThreadAttributes(attributes) || parameters == nullptr ||
        !IsSchedulingPriority(ThreadAttributePolicy(*attributes), parameters->sched_priority)) {
        return EINVAL;
    }
    *attributes =
        (*attributes & ~kAttrPriorityMask) | (parameters->sched_priority << kAttrPriorityShift);
    return 0;
}
