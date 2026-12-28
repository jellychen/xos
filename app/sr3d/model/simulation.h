/** @file simulation.h
 *  @brief Document-wide acceleration and optional Z=0 bed. UI units are hundredths.
 */
#ifndef APP_SR3D_MODEL_SIMULATION_H
#define APP_SR3D_MODEL_SIMULATION_H
#include <array>

namespace XOS::Sr3d::Detail {
inline constexpr int kDefaultEnd = 120;
inline constexpr int kLastFrame  = 9999;

struct PlayRange {
    int  start_ = 0, end_ = kDefaultEnd, fps_ = 24;
    bool operator==(const PlayRange&) const = default;

    [[nodiscard]] bool Valid() const {
        return start_ >= 0 && start_ < end_ && end_ <= kLastFrame &&
               (fps_ == 24 || fps_ == 30 || fps_ == 60);
    }
};

struct Simulation {
    inline static constexpr std::array<std::array<int, 3>, 3> kGravity{
        {{0, 0, -981}, {0, 0, -162}, {0, 0, 0}}
    };

    std::array<int, 3> gravity_{0, 0, -981};
    int                quality_  = 0;
    bool               ground_   = true;
    int                friction_ = 50;
    int                bounce_   = 15;
    bool               enabled_  = true;
    PlayRange          range_;
    bool               operator==(const Simulation&) const = default;

    [[nodiscard]] bool Valid() const {
        for (int v : gravity_) {
            if (v < -5000 || v > 5000) {
                return false;
            }
        }
        return range_.Valid() && unsigned(quality_) <= 2 && unsigned(friction_) <= 100 &&
               unsigned(bounce_) <= 100;
    }
};
}
#endif
