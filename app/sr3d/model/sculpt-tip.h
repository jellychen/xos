/**
 * @file sculpt-tip.h
 * @brief Nominal stamp and half-strength contour in a flat, camera-facing plane.
 */
#ifndef SR3D_MODEL_SCULPT_TIP_H
#define SR3D_MODEL_SCULPT_TIP_H
#include "sculpt-catalog.h"
#include "components/turbo-shape/sculpter/stroke/falloff.h"

namespace XOS::Sr3d::Detail {

inline double TipFalloff(int value) noexcept {
    return std::clamp(value / 55., .05, 2.);
}

struct SculptTip {
    float half_ = .5f, aspect_ = 1.f, rim_ = 1.f;
    bool  follows_ = false;

    // Only solve on a brush/profile change. Pointer movement draws cached contours.
    static SculptTip For(SculptTool tool, int falloff) {
        SculptTip t;
        if (tool == SculptTool::ELASTIC_GRAB || tool == SculptTool::ELASTIC_SNAKE_HOOK) {
            // Elastic response extends outside the nominal cursor.
            t.half_ = 0.f;
            return t;
        }
        const double power = TipFalloff(falloff);
        double       a = 0., b = 1.;
        for (int i = 0; i < 18; ++i) {
            const double middle = (a + b) * .5;
            if (TS::Sculpter::TipWeight(tool, middle, power) > .5) {
                a = middle;
            } else {
                b = middle;
            }
        }
        if (tool == SculptTool::PAINT_SQUARE) {
            t.aspect_ = .7f;
            t.rim_    = .17613636f;
        } else if (tool == SculptTool::BLEND_SQUARE || tool == SculptTool::PAINT_BLEND) {
            t.rim_ = .4f;
        } else if (tool == SculptTool::CLAY_STRIPS) {
            t.rim_     = .15f;
            t.follows_ = true;
        }
        t.half_ = 1.f - t.rim_ * (1.f - float(a));
        return t;
    }
};

}
#endif
