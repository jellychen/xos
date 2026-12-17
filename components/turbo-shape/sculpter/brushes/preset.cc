/**
 * @file preset.cc
 * @brief Maps the mesh sculpting shelf to native brush settings.
 */

#include "preset.h"

namespace XOS::TS::Sculpter {

namespace {

/**
 * @brief Mesh sculpting shelf measured on Blender 5.1.2, without external brush assets.
 */
constexpr Preset kPresets[] = {
    {             Tool::AIRBRUSH,                    "Airbrush",               "PAINT",                  1},
    {  Tool::BEND_BOUNDARY_CLOTH,         "Bend Boundary Cloth",            "BOUNDARY",                0.5},
    {     Tool::BEND_TWIST_CLOTH,            "Bend/Twist Cloth",                "POSE",                0.5},
    {           Tool::BLEND_HARD,                  "Blend Hard",               "PAINT",                  1},
    {           Tool::BLEND_SOFT,                  "Blend Soft",               "PAINT",                  1},
    {         Tool::BLEND_SQUARE,                "Blend Square",               "PAINT",                  1},
    {                 Tool::BLOB,                        "Blob",                "BLOB",                0.5},
    {                 Tool::BLUR,                        "Blur",                "BLUR",                  1},
    {             Tool::BOUNDARY,                    "Boundary",            "BOUNDARY",                0.5},
    {                 Tool::CLAY,                        "Clay",                "CLAY",                0.3},
    {          Tool::CLAY_STRIPS,                 "Clay Strips",         "CLAY_STRIPS",                0.5},
    {           Tool::CLAY_THUMB,                  "Clay Thumb",          "CLAY_THUMB",                0.5},
    {               Tool::CREASE,               "Crease Polish",              "CREASE",               0.25},
    {         Tool::CREASE_SHARP,                "Crease Sharp",              "CREASE",                0.6},
    {              Tool::DENSITY,                     "Density",            "SIMPLIFY",                0.5},
    {           Tool::DRAG_CLOTH,                  "Drag Cloth",               "CLOTH",                0.6},
    {                 Tool::DRAW,                        "Draw",                "DRAW",                0.5},
    {           Tool::DRAW_SHARP,                  "Draw Sharp",          "DRAW_SHARP",                0.5},
    {         Tool::ELASTIC_GRAB,                "Elastic Grab",      "ELASTIC_DEFORM",                0.5},
    {   Tool::ELASTIC_SNAKE_HOOK,          "Elastic Snake Hook",          "SNAKE_HOOK",                  1},
    {   Tool::ERASE_DISPLACEMENT, "Erase Multires Displacement", "DISPLACEMENT_ERASER",                  1},
    {Tool::EXPAND_CONTRACT_CLOTH,       "Expand/Contract Cloth",               "CLOTH",                0.6},
    {       Tool::FACE_SET_PAINT,              "Face Set Paint",      "DRAW_FACE_SETS",                0.5},
    {                 Tool::FILL,                 "Fill/Deepen",               "PLANE",                0.7},
    {              Tool::FLATTEN,            "Flatten/Contrast",               "PLANE",                0.5},
    {                 Tool::GRAB,                        "Grab",                "GRAB",                0.4},
    {              Tool::GRAB_2D,                     "Grab 2D",                "GRAB",                0.4},
    {           Tool::GRAB_CLOTH,                  "Grab Cloth",               "CLOTH",                  1},
    {    Tool::GRAB_PLANAR_CLOTH,           "Grab Planar Cloth",               "CLOTH",                0.5},
    {    Tool::GRAB_RANDOM_CLOTH,           "Grab Random Cloth",               "CLOTH",                  1},
    {      Tool::GRAB_SILHOUETTE,             "Grab Silhouette",                "GRAB",                0.4},
    {        Tool::INFLATE_CLOTH,               "Inflate Cloth",               "CLOTH",                0.3},
    {              Tool::INFLATE,             "Inflate/Deflate",             "INFLATE",                0.5},
    {                Tool::LAYER,                       "Layer",               "LAYER",                  1},
    {                 Tool::MASK,                        "Mask",                "MASK",                  1},
    {                Tool::NUDGE,                       "Nudge",               "NUDGE",                0.5},
    {          Tool::PAINT_BLEND,                 "Paint Blend",               "PAINT",                  1},
    {           Tool::PAINT_HARD,                  "Paint Hard",               "PAINT",                  1},
    {  Tool::PAINT_HARD_PRESSURE,         "Paint Hard Pressure",               "PAINT",                  1},
    {           Tool::PAINT_SOFT,                  "Paint Soft",               "PAINT",                  1},
    {  Tool::PAINT_SOFT_PRESSURE,         "Paint Soft Pressure",               "PAINT",                  1},
    {         Tool::PAINT_SQUARE,                "Paint Square",               "PAINT",                  1},
    {    Tool::PINCH_FOLDS_CLOTH,           "Pinch Folds Cloth",               "CLOTH",                0.5},
    {    Tool::PINCH_POINT_CLOTH,           "Pinch Point Cloth",               "CLOTH",                0.3},
    {                Tool::PINCH,               "Pinch/Magnify",               "PINCH",                0.5},
    {              Tool::PLATEAU,                     "Plateau",               "PLANE",                0.6},
    {                 Tool::POSE,                        "Pose",                "POSE",                0.5},
    {                 Tool::PULL,                        "Pull",          "SNAKE_HOOK",                0.4},
    {           Tool::PUSH_CLOTH,                  "Push Cloth",               "CLOTH", 0.8493039011955261},
    {          Tool::RELAX_PINCH,                 "Relax Pinch",            "TOPOLOGY",                  1},
    {          Tool::RELAX_SLIDE,                 "Relax Slide",            "TOPOLOGY",                  1},
    {    Tool::SCRAPE_MULTIPLANE,           "Scrape Multiplane",   "MULTIPLANE_SCRAPE",                0.7},
    {               Tool::SCRAPE,                 "Scrape/Fill",               "PLANE",                0.7},
    {              Tool::SHARPEN,                     "Sharpen",               "SMEAR",                0.6},
    {                Tool::SMEAR,                       "Smear",               "SMEAR",                0.6},
    {   Tool::SMEAR_DISPLACEMENT, "Smear Multires Displacement",  "DISPLACEMENT_SMEAR",                  1},
    {               Tool::SMOOTH,                      "Smooth",              "SMOOTH",                0.7},
    {           Tool::SNAKE_HOOK,                  "Snake Hook",          "SNAKE_HOOK",                  1},
    {   Tool::STRETCH_MOVE_CLOTH,          "Stretch/Move Cloth",                "POSE",                0.5},
    {                Tool::THUMB,                       "Thumb",               "THUMB",                0.5},
    {                 Tool::TRIM,                        "Trim",               "PLANE",                0.7},
    {                Tool::TWIST,                       "Twist",              "ROTATE",                  1},
    { Tool::TWIST_BOUNDARY_CLOTH,        "Twist Boundary Cloth",            "BOUNDARY",                0.5},
};

}

/**
 * @brief Exposes the catalog without constructing per-session descriptors.
 * @return Process-lifetime preset records.
 */
std::span<const Preset> Presets() noexcept {
    return kPresets;
}

/**
 * @brief Accepts asset names containing a trailing space such as Grab Planar Cloth.
 * @param name Brush name supplied by the caller.
 * @return Static record or null when the name is unknown.
 */
const Preset* FindPreset(std::string_view name) noexcept {
    while (name.ends_with(' ')) {
        name.remove_suffix(1);
    }
    for (const auto& preset : kPresets) {
        if (preset.name_ == name) {
            return &preset;
        }
    }
    return nullptr;
}

}
