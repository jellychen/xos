/**
 * @file spawn-options.cc
 * @brief Common C linkage for ordered spawn actions and process attributes.
 */

#include "abi/scheduler.h"
#include "user/include/errno.h"
#include "user/include/spawn.h"

using XOS::MiniOS::Abi::IsSchedulingPolicy;
using XOS::MiniOS::Abi::kSchedMaximumPriority;

/**
 * @brief Initializes the default spawn attributes.
 * @param attributes Writable attribute storage.
 * @return Zero or a positive error number.
 */
extern "C" int posix_spawnattr_init(posix_spawnattr_t* attributes) noexcept {
    if (attributes == nullptr) {
        return EINVAL;
    }
    *attributes = {};
    return 0;
}

/**
 * @brief Destroys the spawn attributes.
 * @param attributes Initialized spawn attributes.
 * @return Zero or a positive error number.
 */
extern "C" int posix_spawnattr_destroy(posix_spawnattr_t* attributes) noexcept {
    return posix_spawnattr_init(attributes);
}

/**
 * @brief Reads the spawn flags.
 * @param attributes Initialized spawn attributes.
 * @param value Receives the stored value.
 * @return Zero or a positive error number.
 */
extern "C" int posix_spawnattr_getflags(
    const posix_spawnattr_t* attributes,
    short*                   value) noexcept {
    if (attributes == nullptr || value == nullptr) {
        return EINVAL;
    }
    *value = static_cast<short>(attributes->flags_);
    return 0;
}

/**
 * @brief Changes the spawn flags.
 * @param attributes Initialized spawn attributes.
 * @param value Value to store, applied when its flag is set.
 * @return Zero or a positive error number.
 */
extern "C" int posix_spawnattr_setflags(posix_spawnattr_t* attributes, short value) noexcept {
    if (attributes == nullptr || (static_cast<unsigned>(value) & ~MINIOS_SPAWN_VALID_FLAGS) != 0) {
        return EINVAL;
    }

    attributes->flags_ = value;
    return 0;
}

/**
 * @brief Reads the stored spawn scheduling policy.
 * @param attributes Initialized spawn attributes.
 * @param policy Receives the stored policy.
 * @return Zero or a positive error number.
 */
extern "C" int posix_spawnattr_getschedpolicy(
    const posix_spawnattr_t* attributes,
    int*                     policy) noexcept {
    if (attributes == nullptr || policy == nullptr) {
        return EINVAL;
    }
    *policy = attributes->sched_policy_;
    return 0;
}

/**
 * @brief Stores a supported spawn scheduling policy.
 * @param attributes Initialized spawn attributes.
 * @param policy Requested scheduling policy.
 * @return Zero or a positive error number.
 */
extern "C" int posix_spawnattr_setschedpolicy(posix_spawnattr_t* attributes, int policy) noexcept {
    if (attributes == nullptr || !IsSchedulingPolicy(policy)) {
        return EINVAL;
    }

    attributes->sched_policy_ = policy;
    return 0;
}

/**
 * @brief Reads the stored spawn scheduling priority.
 * @param attributes Initialized spawn attributes.
 * @param parameters Receives the stored priority.
 * @return Zero or a positive error number.
 */
extern "C" int posix_spawnattr_getschedparam(
    const posix_spawnattr_t* attributes,
    sched_param*             parameters) noexcept {
    if (attributes == nullptr || parameters == nullptr) {
        return EINVAL;
    }

    parameters->sched_priority = attributes->sched_priority_;
    return 0;
}

/**
 * @brief Stores a priority for the policy selected when spawning.
 * @param attributes Initialized spawn attributes.
 * @param parameters Requested priority.
 * @return Zero or a positive error number.
 */
extern "C" int posix_spawnattr_setschedparam(
    posix_spawnattr_t* attributes,
    const sched_param* parameters) noexcept {
    if (attributes == nullptr || parameters == nullptr || parameters->sched_priority < 0 ||
        parameters->sched_priority > kSchedMaximumPriority) {
        return EINVAL;
    }

    attributes->sched_priority_ = parameters->sched_priority;
    return 0;
}

/**
 * @brief Reads the spawn process group.
 * @param attributes Initialized spawn attributes.
 * @param value Receives the stored value.
 * @return Zero or a positive error number.
 */
extern "C" int posix_spawnattr_getpgroup(
    const posix_spawnattr_t* attributes,
    pid_t*                   value) noexcept {
    if (attributes == nullptr || value == nullptr) {
        return EINVAL;
    }
    *value = static_cast<pid_t>(attributes->group_);
    return 0;
}

/**
 * @brief Changes the spawn process group.
 * @param attributes Initialized spawn attributes.
 * @param value Value to store, applied when its flag is set.
 * @return Zero or a positive error number.
 */
extern "C" int posix_spawnattr_setpgroup(posix_spawnattr_t* attributes, pid_t value) noexcept {
    if (attributes == nullptr || value < 0) {
        return EINVAL;
    }

    attributes->group_ = value;
    return 0;
}

/**
 * @brief Reads the signals reset to their default disposition.
 * @param attributes Initialized spawn attributes.
 * @param value Receives the stored value.
 * @return Zero or a positive error number.
 */
extern "C" int posix_spawnattr_getsigdefault(
    const posix_spawnattr_t* attributes,
    sigset_t*                value) noexcept {
    if (attributes == nullptr || value == nullptr) {
        return EINVAL;
    }
    *value = static_cast<sigset_t>(attributes->defaults_);
    return 0;
}

/**
 * @brief Changes the signals reset to their default disposition.
 * @param attributes Initialized spawn attributes.
 * @param value Value to store, applied when its flag is set.
 * @return Zero or a positive error number.
 */
extern "C" int posix_spawnattr_setsigdefault(
    posix_spawnattr_t* attributes,
    const sigset_t*    value) noexcept {
    if (attributes == nullptr || value == nullptr) {
        return EINVAL;
    }

    attributes->defaults_ = *value;
    return 0;
}

/**
 * @brief Reads the initial blocked signal set.
 * @param attributes Initialized spawn attributes.
 * @param value Receives the stored value.
 * @return Zero or a positive error number.
 */
extern "C" int posix_spawnattr_getsigmask(
    const posix_spawnattr_t* attributes,
    sigset_t*                value) noexcept {
    if (attributes == nullptr || value == nullptr) {
        return EINVAL;
    }
    *value = static_cast<sigset_t>(attributes->mask_);
    return 0;
}

/**
 * @brief Changes the initial blocked signal set.
 * @param attributes Initialized spawn attributes.
 * @param value Value to store, applied when its flag is set.
 * @return Zero or a positive error number.
 */
extern "C" int posix_spawnattr_setsigmask(
    posix_spawnattr_t* attributes,
    const sigset_t*    value) noexcept {
    if (attributes == nullptr || value == nullptr) {
        return EINVAL;
    }

    attributes->mask_ = *value;
    return 0;
}

/**
 * @brief Initializes a bounded list of spawn file actions.
 * @param actions Writable container.
 * @return Zero, or EINVAL for a null pointer.
 */
extern "C" int posix_spawn_file_actions_init(posix_spawn_file_actions_t* actions) noexcept {
    if (actions == nullptr) {
        return EINVAL;
    }
    *actions = {};
    return 0;
}

/**
 * @brief Discards a spawn action list.
 * @param actions Initialized container.
 * @return Zero, or EINVAL for a null pointer.
 */
extern "C" int posix_spawn_file_actions_destroy(posix_spawn_file_actions_t* actions) noexcept {
    return posix_spawn_file_actions_init(actions);
}

namespace {

/**
 * @brief Adds a prepared action to the end of a bounded list.
 * @param actions Initialized container.
 * @param action Copied descriptor operation.
 * @return Zero or a positive error number.
 */
int AppendAction(posix_spawn_file_actions_t* actions, const MiniOSSpawnAction& action) noexcept {
    if (actions == nullptr || actions->count_ > MINIOS_SPAWN_ACTION_LIMIT) {
        return EINVAL;
    }
    if (actions->count_ == MINIOS_SPAWN_ACTION_LIMIT) {
        return ENOMEM;
    }
    actions->values_[actions->count_++] = action;
    return 0;
}

}  // namespace

/**
 * @brief Adds a close operation for the child.
 * @param actions Initialized container.
 * @param fd Descriptor to close.
 * @return Zero or a positive error number.
 */
extern "C" int posix_spawn_file_actions_addclose(
    posix_spawn_file_actions_t* actions,
    int                         fd) noexcept {
    return fd < 0 ? EBADF : AppendAction(actions, {MINIOS_SPAWN_CLOSE, fd, 0, 0, 0, {}});
}

/**
 * @brief Adds an inherited descriptor duplication for the child.
 * @param actions Initialized container.
 * @param fd Source descriptor.
 * @param target Destination descriptor.
 * @return Zero or a positive error number.
 */
extern "C" int
posix_spawn_file_actions_adddup2(posix_spawn_file_actions_t* actions, int fd, int target) noexcept {
    return fd < 0 || target < 0 ? EBADF
                                : AppendAction(actions, {MINIOS_SPAWN_DUP2, fd, target, 0, 0, {}});
}

/**
 * @brief Copies an open action and pathname for child-side descriptor installation.
 * @param actions Initialized container.
 * @param fd Destination descriptor.
 * @param path Readable NUL-terminated pathname.
 * @param flags Open flags.
 * @param mode Creation permissions.
 * @return Zero or a positive error.
 */
extern "C" int posix_spawn_file_actions_addopen(
    posix_spawn_file_actions_t* actions,
    int                         fd,
    const char*                 path,
    int                         flags,
    mode_t                      mode) noexcept {
    if (fd < 0 || path == nullptr) {
        return fd < 0 ? EBADF : EINVAL;
    }
    MiniOSSpawnAction action{MINIOS_SPAWN_OPEN, 0, fd, static_cast<unsigned>(flags), mode, {}};
    for (size_t index = 0; index < sizeof(action.path_); ++index) {
        action.path_[index] = path[index];
        if (path[index] == '\0') {
            return AppendAction(actions, action);
        }
    }
    return ENAMETOOLONG;
}
