/**
 * @file
 * @brief Compares sliced material outlines independent of each loop's start vertex.
 */

#ifndef PRINTER_SLICER_GEOMETRY_SAME_OUTLINES_H
#define PRINTER_SLICER_GEOMETRY_SAME_OUTLINES_H

#include "../layer.h"

#include <algorithm>

namespace XOS::PrinterSlicer::Detail {

/**
 * @brief Returns true only for identical geometric boundaries, allowing a cyclic change of start.
 * @param a First section.
 * @param b Adjacent section.
 * @return True if the deposition shape is unchanged.
 */
inline bool SameOutlines(const Layer& a, const Layer& b) {
    if (a.contours_.size() != b.contours_.size()) {
        return false;
    }
    for (std::size_t i = 0; i < a.contours_.size(); ++i) {
        const auto& first  = a.contours_[i].points_;
        const auto& second = b.contours_[i].points_;
        if (first.size() != second.size() || a.contours_[i].hole_ != b.contours_[i].hole_) {
            return false;
        }
        if (first.empty()) {
            continue;
        }
        const auto start = std::find(second.begin(), second.end(), first.front());
        if (start == second.end() || !std::equal(start, second.end(), first.begin()) ||
            !std::equal(second.begin(), start, first.begin() + (second.end() - start))) {
            return false;
        }
    }
    return true;
}

}

#endif
