/**
 * @file path-storage.cc
 * @brief Contour storage used for assembly of the PathOps intersection graph.
 */

#include "storage.h"

namespace XOS::Picasso::Detail::Boolean {

/**
 * @brief Emit a clockwise rectangle from the top left.
 * @param bounds Sorted rectangle.
 * @return Closed contour.
 */
ContourPath ContourPath::Rect(FloatRect bounds) {
    auto               quad = bounds.ToQuad();
    ContourPathBuilder path;
    path.MoveTo(quad[0]);
    for (int i = 1; i < 4; ++i) {
        path.LineTo(quad[i]);
    }
    path.Close();
    return path.Detach();
}

/**
 * @brief Append partial contours with optional connection of the first segment.
 * @param other Contours in forward order.
 * @param mode How to handle the initial move.
 */
void ContourPathBuilder::AddPath(const ContourPath& other, AddPathMode mode) {
    if (other.IsEmpty()) {
        return;
    }
    if (mode == APPEND_ADD_PATH_MODE || IsEmpty()) {
        AddRaw(other);
        return;
    }
    if (pts_.back() != other.pts_.front()) {
        LineTo(other.pts_.front());
    }
    verbs_.insert(verbs_.end(), other.verbs_.begin() + 1, other.verbs_.end());
    pts_.insert(pts_.end(), other.pts_.begin() + 1, other.pts_.end());
}

/**
 * @brief Stitch one open partial contour backwards, reversing cubic control order.
 * @param out Destination already positioned at the final endpoint.
 * @param path Partial contour.
 */
void ContourPathPriv::ReversePathTo(ContourPathBuilder* out, const ContourPath& path) {
    size_t i = path.pts_.size() - 1;
    for (auto v = path.verbs_.rbegin(); v != path.verbs_.rend(); ++v) {
        switch (*v) {
        case ContourPathVerb::MOVE: return;
        case ContourPathVerb::CUBIC:
            out->CubicTo(path.pts_[i - 1], path.pts_[i - 2], path.pts_[i - 3]);
            i -= 3;
            break;
        case ContourPathVerb::QUAD:
            out->QuadTo(path.pts_[i - 1], path.pts_[i - 2]);
            i -= 2;
            break;
        case ContourPathVerb::LINE: out->LineTo(path.pts_[--i]); break;
        default:                    break;
        }
    }
}

/**
 * @brief Start a reversed partial contour in a fresh builder.
 * @param out Destination path.
 * @param path Open contour.
 */
void ContourPathPriv::ReverseAddPath(ContourPathBuilder* out, const ContourPath& path) {
    if (path.pts_.empty()) {
        return;
    }
    out->MoveTo(path.pts_.back());
    ReversePathTo(out, path);
}
}
