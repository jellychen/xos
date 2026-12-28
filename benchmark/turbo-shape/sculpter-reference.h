/**
 * @file sculpter-reference.h
 * @brief Shared Blender fixture protocol for both geometry entry points.
 */
#ifndef TS_TEST_SCULPTER_REFERENCE_H
#define TS_TEST_SCULPTER_REFERENCE_H

#include <sculpter/sculpter.h>
#include <array>
#include <cstdio>

namespace XOS::TS::Test {
/**
 * @brief Emits the catalog and unrounded per-vertex data for the Blender comparison script.
 */
void EmitSculptReference(const auto& replay) {
    using namespace Sculpter;
    for (const auto& preset : Presets()) {
        std::printf(
            "preset,%.*s,%.*s,%.9g\n",
            int(preset.name_.size()),
            preset.name_.data(),
            int(preset.family_.size()),
            preset.family_.data(),
            preset.strength_);
    }
    constexpr std::array kTools{
        Tool::DRAW,
        Tool::INFLATE,
        Tool::DRAW_SHARP,
        Tool::BLOB,
        Tool::CREASE,
        Tool::CREASE_SHARP,
        Tool::LAYER,
        Tool::MASK,
        Tool::DRAW};
    for (double strength : {0.25, 0.5, 0.75}) {
        for (size_t i = 0; i < kTools.size(); ++i) {
            Brush brush(kTools[i], 0.5);
            brush.strength_ = strength;
            brush.mirror_.x = i + 1 == kTools.size();
            const Sample sample{
                {brush.mirror_.x ? 0.5 : 0, 0, 0}
            };
            std::printf("case,%zu,%.2f\n", i, strength);
            replay(brush, sample);
        }
    }
}
}
#endif
