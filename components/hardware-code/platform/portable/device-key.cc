/**
 * @file device-key.cc
 * @brief Rejects strict enrollment on targets without a hardware proof backend.
 */

#include "../../device-key.h"

namespace XOS::HardwareCode::Detail {

/**
 * @brief Prevents accidental downgrade to a copyable token.
 * @param scope Unused product digest.
 * @param enroll Unused creation policy.
 * @return No value on targets without a verified device key provider.
 */
std::optional<Code> ProveKey(const Code& scope, bool enroll) noexcept {
    static_cast<void>(scope);
    static_cast<void>(enroll);
    return {};
}
}
