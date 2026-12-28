/**
 * @file restrictions.cc
 * @brief Inspects process security flags and visible cgroup v2 resource limits.
 */

#include "../../me.h"

#include <fstream>
#include <limits>

namespace XOS::Me {

namespace {

/**
 * @brief Accounts for the finite limits of one visible cgroup.
 * @param directory Borrowed absolute cgroup directory.
 * @param result Caller-owned snapshot receiving the tightest observed limits.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
void ReadLimits(const std::string& directory, Restrictions& result) {
    /*
     * A literal max indicates no local ceiling. Parents can still impose a limit.
     */
    std::uint64_t bytes = 0;
    if (std::ifstream(directory + "/memory.max") >> bytes &&
        (!result.memory_limit_bytes_ || bytes < *result.memory_limit_bytes_)) {
        result.memory_limit_bytes_ = bytes;
    }

    /*
     * cpu.max records a budget and a period in microseconds.
     */
    std::uint64_t budget = 0;
    std::uint64_t period = 0;
    if (std::ifstream(directory + "/cpu.max") >> budget >> period && period > 0) {
        const double quota = static_cast<double>(budget) / period;
        if (!result.cpu_quota_ || quota < *result.cpu_quota_) {
            result.cpu_quota_ = quota;
        }
    }
}

}  // namespace

/**
 * @brief Inspects observable sandbox and container restrictions.
 * @return An owned snapshot with unavailable policy fields left empty.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
[[nodiscard]] Restrictions GetRestrictions() {
    /*
     * Filter mode and no-new-privileges can be present independently.
     */
    Restrictions  result;
    std::ifstream status("/proc/self/status");
    std::string   field;
    unsigned      value = 0;
    while (status >> field) {
        if (field == "Seccomp:" && status >> value) {
            result.seccomp_mode_ = value;
        } else if (field == "NoNewPrivs:" && status >> value) {
            result.no_new_privileges_ = value != 0;
        }
        status.ignore(std::numeric_limits<std::streamsize>::max(), '\n');
    }

    /*
     * Only the unified hierarchy has the 0:: prefix. Namespace-relative parent
     * paths must never escape the conventional cgroup mount.
     */
    std::ifstream groups("/proc/self/cgroup");
    while (std::getline(groups, field)) {
        if (!field.starts_with("0::/")) {
            continue;
        }
        result.control_group_ = field.substr(3);
        if ((field + "/").find("/../") != field.npos) {
            break;
        }

        /*
         * Walk from the leaf to the mount root, including inherited constraints.
         */
        const std::string root      = "/sys/fs/cgroup";
        std::string       directory = root + *result.control_group_;
        while (directory.size() > root.size()) {
            ReadLimits(directory, result);
            directory.resize(directory.rfind('/'));
        }
        ReadLimits(root, result);
        break;
    }
    return result;
}

}  // namespace XOS::Me
