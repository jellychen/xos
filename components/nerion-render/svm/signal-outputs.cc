/**
 * @file signal-outputs.cc
 * @brief Pack channel headers for shared material programs.
 */

#include "signal-outputs.h"

namespace XOS::Nerion::Detail {

/**
 * @brief Preserve the ordinary inline terms and the two endpoints of each redirected channel.
 * @param response Published material response.
 * @param rows Three fixed parameter rows per surface input.
 */
void SignalOutputs::Pack(
    const ViewResponse&                           response,
    std::span<glm::vec4, ViewResponse::COUNT * 3> rows) const noexcept {
    response.Pack(rows);
    for (unsigned i = 0; i < ViewResponse::COUNT; ++i) {
        if (response.programs_[i]) {
            rows[3 * i] = glm::vec4{glm::vec3{channels_[i]}, kShared};
        }
    }
}

}  // namespace XOS::Nerion::Detail
