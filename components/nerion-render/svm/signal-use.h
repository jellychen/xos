/**
 * @file signal-use.h
 * @brief Determine which input edges participate in one material variant.
 */

#ifndef NXR_NERION_RENDER_SVM_SIGNAL_USE_H
#define NXR_NERION_RENDER_SVM_SIGNAL_USE_H

#include <string_view>

namespace XOS::Nerion::Detail {

/**
 * @brief Reverse dependency facts for one producer in a frozen graph.
 * @details Mark the output first, then visit consumers before their producers.
 * A shared producer remains reachable if any retained socket uses it.
 */
struct SignalUse {
    /**
     * @brief At least one path from this producer reaches the material output.
     */
    bool reachable_{};

    /**
     * @brief All retained consumers use this expression as a mix factor.
     */
    bool weight_{true};

    /**
     * @brief The preview closure consumes just color and an optional normal.
     */
    bool preview_{};

    /**
     * @brief The forward Principled closure has no diffuse width input.
     */
    bool omit_diffuse_width_{};

    /**
     * @brief Test a consumer edge before planning textures and registers.
     * @param port Input socket on this node.
     * @return Whether the active variant reads this connection.
     */
    [[nodiscard]] bool Reads(std::string_view port) const noexcept {
        return (!omit_diffuse_width_ || port != "diffuseRoughness") &&
               (!preview_ || port == "color" || port == "normal");
    }
};

}

#endif
