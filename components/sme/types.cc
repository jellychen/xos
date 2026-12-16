/**
 * @file types.cc
 * @brief Select the pattern for a port role.
 */

#include "types.h"

namespace XOS::Sme {

/**
 * @brief Select the service namespace for a validated port role.
 * @param role Endpoint capability.
 * @return Matching service pattern.
 */
Pattern GetPattern(Role role) noexcept {
    switch (role) {
    case Role::PUBLISHER:
    case Role::SUBSCRIBER: return Pattern::PUBLISH_SUBSCRIBE;
    case Role::CLIENT:
    case Role::SERVER:     return Pattern::REQUEST_RESPONSE;
    case Role::NOTIFIER:
    case Role::LISTENER:   return Pattern::EVENT;
    case Role::WRITER:
    case Role::READER:     return Pattern::BLACKBOARD;
    }
    return Pattern::PUBLISH_SUBSCRIBE;
}

}  // namespace XOS::Sme
