/**
 * @file lighting.h
 * @brief Window-local scene lighting stored alongside document geometry.
 */
#ifndef APP_SR3D_MODEL_LIGHTING_H
#define APP_SR3D_MODEL_LIGHTING_H

#include "lamp.h"
#include <memory>
#include <vector>

namespace XOS::Sr3d::Detail {
struct Panorama;

/** @brief Ambient irradiance and environment radiance are independent. */
struct Lighting {
    static constexpr int kLimit = 64;
    std::vector<Lamp>    lamps_;
    int                  environment_ = 0;
    int                  ibl_color_   = 0xffffff;
    int                  ibl_energy_  = 30;
    int                  ambient_     = 0xffffff;
    int                  energy_      = 10;
    bool                 enabled_     = false;

    /**
     * @brief Optional immutable panorama shared by document history.
     */
    std::shared_ptr<const Panorama> panorama_;
    /**
     * @brief Horizontal rotation in degrees and independent contribution switches.
     */
    int rotation_ = 0;
    bool ibl_on_ = true;
    bool ambient_on_ = true;

    /** @brief Compare lighting without transient focus or native resource handles. */
    bool operator==(const Lighting&) const = default;
};

}
#endif
