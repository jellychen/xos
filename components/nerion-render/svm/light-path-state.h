/**
 * @file light-path-state.h
 * @brief Track the incoming event and accumulated depths used by Light Path sockets.
 */

#ifndef NXR_NERION_RENDER_SVM_LIGHT_PATH_STATE_H
#define NXR_NERION_RENDER_SVM_LIGHT_PATH_STATE_H

namespace XOS::Nerion::Detail {

/**
 * @brief Begin on a camera ray and retain counters across transparent crossings.
 * @details Flag bits zero through seven follow the socket order. Only a reflected
 * event contributes to diffuse or glossy depth. Transmission has its own depth
 * even though its ray type can also be glossy and singular.
 */
struct LightPathState {
    /**
     * @brief The eight exposed ray classes followed by a sampled emitter endpoint.
     */
    static constexpr unsigned kCamera = 1, kShadow = 2, kDiffuse = 4, kGlossy = 8, kSingular = 16,
                              kReflection = 32, kTransmission = 64, kVolume = 128, kEmission = 256;

    /**
     * @brief Light Path output that depends on segment length even for camera rays.
     */
    static constexpr unsigned kRayLength = 8;

    /**
     * @brief Current ray class mask and counts of the accepted scattering events.
     */
    unsigned flags_ = kCamera, diffuse_ = 0, glossy_ = 0, transmission_ = 0, transparent_ = 0;

    /**
     * @brief Medium collisions contribute to total depth independently of all surface counters.
     */
    unsigned volume_{};

    /**
     * @brief Portal crossings count as transparent events, independently of ordinary scattering.
     */
    unsigned portal_{};

    /**
     * @brief Compact spatial differential at this hit and angular growth per world unit.
     */
    float footprint_{}, spread_{};

    /**
     * @brief Commit the event that produced the outgoing path segment.
     * @param diffuse Whether the sampled event was diffuse reflection or transmission.
     * @param singular Whether the sampled event was specular with discrete probability.
     * @param transmission Whether the outgoing ray crossed the boundary.
     */
    void Scatter(bool diffuse, bool singular, bool transmission) noexcept {
        flags_ = (diffuse ? kDiffuse : kGlossy) | (singular ? kSingular : 0u) |
                 (transmission ? kTransmission : kReflection);
        if (transmission) {
            ++transmission_;
        } else if (diffuse) {
            ++diffuse_;
        } else {
            ++glossy_;
        }
    }

    /**
     * @brief Commit an outgoing phase sample and retain the previous surface depths.
     */
    void ScatterVolume() noexcept {
        flags_ = kVolume;
        ++volume_;
    }

    /**
     * @brief Visit a directly sampled emitter without consuming a scattering lobe.
     * @return A separate state for the light connection.
     */
    [[nodiscard]] LightPathState Emitter() const noexcept {
        auto endpoint   = *this;
        endpoint.flags_ = kEmission;
        return endpoint;
    }

    /**
     * @brief Read one selected output of a Light Path instruction.
     * @param socket Zero-based output in shader declaration order.
     * @param distance Length of the current ray segment in scene units.
     * @return Scalar signal or zero for an unknown socket.
     */
    [[nodiscard]] float Read(unsigned socket, float distance) const noexcept {
        if (socket < kRayLength) {
            return float((flags_ >> socket) & 1u);
        }
        switch (socket) {
        case kRayLength: return distance;
        case 9:
            return float(
                diffuse_ + glossy_ + transmission_ + volume_ +
                ((flags_ & (kShadow | kEmission)) != 0));
        case 10: return float(diffuse_);
        case 11: return float(glossy_);
        case 12: return float(transparent_);
        case 13: return float(transmission_);
        case 14: return float(portal_);
        default: return 0.f;
        }
    }
};

}

#endif
