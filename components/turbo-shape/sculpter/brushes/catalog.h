/**
 * @file catalog.h
 * @brief Immutable factory settings shared by the sculpt engine and client controls.
 */
#ifndef TS_SCULPTER_BRUSHES_CATALOG_H
#define TS_SCULPTER_BRUSHES_CATALOG_H

#include "preset.h"

namespace XOS::TS::Sculpter {

/**
 * @brief Ordered by Tool. Spacing is converted once from diameter to radius units.
 */
inline constexpr Preset kPresets[] = {
    {             Tool::AIRBRUSH,"Airbrush",               "PAINT",1, 20,true, false                                                                                                         },
    {  Tool::BEND_BOUNDARY_CLOTH,   "Bend Boundary Cloth",            "BOUNDARY",                0.5,  6, false, false},
    {     Tool::BEND_TWIST_CLOTH,      "Bend/Twist Cloth",                "POSE",                0.5, 20, false, false},
    {           Tool::BLEND_HARD,            "Blend Hard",               "PAINT",                  1, 20,  true, false},
    {           Tool::BLEND_SOFT,            "Blend Soft",               "PAINT",                  1, 20, false, false},
    {         Tool::BLEND_SQUARE,          "Blend Square",               "PAINT",                  1, 20,  true, false},
    {                 Tool::BLOB,                  "Blob",                "BLOB",                0.5, 20,  true, false},
    {                 Tool::BLUR,                  "Blur",                "BLUR",                  1, 20, false, false},
    {             Tool::BOUNDARY,              "Boundary",            "BOUNDARY",                0.5, 20, false, false},
    {                 Tool::CLAY,                  "Clay",                "CLAY",                0.3,  6,  true, false},
    {          Tool::CLAY_STRIPS,           "Clay Strips",         "CLAY_STRIPS",                0.5, 10,  true, false},
    {           Tool::CLAY_THUMB,            "Clay Thumb",          "CLAY_THUMB",                0.5, 12,  true,  true},
    {               Tool::CREASE,         "Crease Polish",              "CREASE",               0.25, 20,  true, false},
    {         Tool::CREASE_SHARP,          "Crease Sharp",              "CREASE",                0.6,  6,  true, false},
    {              Tool::DENSITY,               "Density",            "SIMPLIFY",                0.5, 20,  true, false},
    {           Tool::DRAG_CLOTH,            "Drag Cloth",               "CLOTH",                0.6, 20,  true, false},
    {                 Tool::DRAW,                  "Draw",                "DRAW",                0.5, 20,  true, false},
    {           Tool::DRAW_SHARP,            "Draw Sharp",          "DRAW_SHARP",                0.5, 10,  true, false},
    {         Tool::ELASTIC_GRAB,          "Elastic Grab",      "ELASTIC_DEFORM",                0.5, 20, false, false},
    {   Tool::ELASTIC_SNAKE_HOOK,    "Elastic Snake Hook",          "SNAKE_HOOK",                  1, 20,  true, false},
    {   Tool::ERASE_DISPLACEMENT,
     "Erase Multires Displacement", "DISPLACEMENT_ERASER",
     1, 20,
     true, false                                                                                                      },
    {Tool::EXPAND_CONTRACT_CLOTH, "Expand/Contract Cloth",               "CLOTH",                0.6, 20,  true, false},
    {       Tool::FACE_SET_PAINT,        "Face Set Paint",      "DRAW_FACE_SETS",                0.5, 20, false, false},
    {                 Tool::FILL,           "Fill/Deepen",               "PLANE",                0.7, 14,  true, false},
    {              Tool::FLATTEN,      "Flatten/Contrast",               "PLANE",                0.5, 20,  true, false},
    {                 Tool::GRAB,                  "Grab",                "GRAB",                0.4, 20, false, false},
    {              Tool::GRAB_2D,               "Grab 2D",                "GRAB",                0.4, 20, false, false},
    {           Tool::GRAB_CLOTH,            "Grab Cloth",               "CLOTH",                  1,  6, false, false},
    {    Tool::GRAB_PLANAR_CLOTH,     "Grab Planar Cloth",               "CLOTH",                0.5,  6, false, false},
    {    Tool::GRAB_RANDOM_CLOTH,     "Grab Random Cloth",               "CLOTH",                  1,  6, false, false},
    {      Tool::GRAB_SILHOUETTE,       "Grab Silhouette",                "GRAB",                0.4, 20, false, false},
    {        Tool::INFLATE_CLOTH,         "Inflate Cloth",               "CLOTH",                0.3, 20,  true, false},
    {              Tool::INFLATE,       "Inflate/Deflate",             "INFLATE",                0.5, 20,  true, false},
    {                Tool::LAYER,                 "Layer",               "LAYER",                  1, 20,  true, false},
    {                 Tool::MASK,                  "Mask",                "MASK",                  1, 20,  true, false},
    {                Tool::NUDGE,                 "Nudge",               "NUDGE",                0.5, 20,  true, false},
    {          Tool::PAINT_BLEND,           "Paint Blend",               "PAINT",                  1, 20, false, false},
    {           Tool::PAINT_HARD,            "Paint Hard",               "PAINT",                  1, 20, false, false},
    {  Tool::PAINT_HARD_PRESSURE,   "Paint Hard Pressure",               "PAINT",                  1, 20, false,  true},
    {           Tool::PAINT_SOFT,            "Paint Soft",               "PAINT",                  1, 20,  true, false},
    {  Tool::PAINT_SOFT_PRESSURE,   "Paint Soft Pressure",               "PAINT",                  1, 20,  true,  true},
    {         Tool::PAINT_SQUARE,          "Paint Square",               "PAINT",                  1, 12, false, false},
    {    Tool::PINCH_FOLDS_CLOTH,     "Pinch Folds Cloth",               "CLOTH",                0.5, 20,  true, false},
    {    Tool::PINCH_POINT_CLOTH,     "Pinch Point Cloth",               "CLOTH",                0.3, 20,  true, false},
    {                Tool::PINCH,         "Pinch/Magnify",               "PINCH",                0.5, 20,  true, false},
    {              Tool::PLATEAU,               "Plateau",               "PLANE",                0.6, 20,  true, false},
    {                 Tool::POSE,                  "Pose",                "POSE",                0.5, 20, false, false},
    {                 Tool::PULL,                  "Pull",          "SNAKE_HOOK",                0.4, 20,  true, false},
    {           Tool::PUSH_CLOTH,            "Push Cloth",               "CLOTH", 0.8493039011955261, 20,  true, false},
    {          Tool::RELAX_PINCH,           "Relax Pinch",            "TOPOLOGY",                  1,  6,  true, false},
    {          Tool::RELAX_SLIDE,           "Relax Slide",            "TOPOLOGY",                  1,  6,  true, false},
    {    Tool::SCRAPE_MULTIPLANE,     "Scrape Multiplane",   "MULTIPLANE_SCRAPE",                0.7, 10,  true, false},
    {               Tool::SCRAPE,           "Scrape/Fill",               "PLANE",                0.7, 14,  true, false},
    {              Tool::SHARPEN,               "Sharpen",               "SMEAR",                0.6, 10,  true, false},
    {                Tool::SMEAR,                 "Smear",               "SMEAR",                0.6, 10, false, false},
    {   Tool::SMEAR_DISPLACEMENT,
     "Smear Multires Displacement",  "DISPLACEMENT_SMEAR",
     1, 10,
     false, false                                                                                                     },
    {               Tool::SMOOTH,                "Smooth",              "SMOOTH",                0.7, 10,  true, false},
    {           Tool::SNAKE_HOOK,            "Snake Hook",          "SNAKE_HOOK",                  1, 20,  true, false},
    {   Tool::STRETCH_MOVE_CLOTH,    "Stretch/Move Cloth",                "POSE",                0.5, 20, false, false},
    {                Tool::THUMB,                 "Thumb",               "THUMB",                0.5, 20, false, false},
    {                 Tool::TRIM,                  "Trim",               "PLANE",                0.7, 14,  true, false},
    {                Tool::TWIST,                 "Twist",              "ROTATE",                  1, 20,  true, false},
    { Tool::TWIST_BOUNDARY_CLOTH,  "Twist Boundary Cloth",            "BOUNDARY",                0.5,  6, false, false},
};

}

#endif
