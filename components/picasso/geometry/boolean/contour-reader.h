/**
 * @file contour-reader.h
 * @brief Iterate commands in raw or implicitly closed order.
 */

#ifndef XOS_PICASSO_GEOMETRY_BOOLEAN_CONTOUR_READER_H
#define XOS_PICASSO_GEOMETRY_BOOLEAN_CONTOUR_READER_H

#include "contour-path.h"

#include <optional>

namespace XOS::Picasso::Detail::Boolean {

/**
 * @brief Borrows controls from the source path or the reader until the next step.
 */
struct Record {
    /**
     * @brief Command selecting the active curve representation.
     */
    ContourPathVerb verb_;

    /**
     * @brief Controls in drawing order, including the implicit start of an edge.
     */
    std::span<const FloatPoint> points_;

    /**
     * @brief Rational weight used only for conic segments.
     */
    const float* weight_ = nullptr;

    /**
     * @brief Read the rational weight associated with a conic record.
     * @return Weight of the middle control.
     */
    float ConicWeight() const {
        return *weight_;
    }
};

/**
 * @brief Walks a borrowed path with optional closing edges synthesized on demand.
 */
class ContourReader {
    /**
     * @brief Borrowed source path that must outlive this reader.
     */
    const ContourPath& path_;

    /**
     * @brief Offset of the next unread control. Offset of the next unread verb.
     */
    size_t v_ = 0, i_ = 0;

    /**
     * @brief Whether the reader emitted a closing line and still owes the close command.
     *     Whether to synthesize closing edges for open contours. Whether a contour is
     *     awaiting closure. Whether to preserve the stored command order without synthesized
     *     edges.
     */
    bool raw_ = true, force_ = false, open_ = false, closing_ = false;

    /**
     * @brief Scratch endpoints of the implicit closing line.
     */
    std::array<FloatPoint, 2> edge_{};

public:

    /**
     * @brief Borrow a control stream for sequential traversal.
     * @param p Borrowed contour stream.
     */
    explicit ContourReader(const ContourPath& p) : path_(p) {
    }

    /**
     * @brief Borrow a control stream for sequential traversal.
     * @param p Borrowed contour stream.
     * @param forceClose Whether to emit missing closing edges.
     */
    ContourReader(const ContourPath& p, bool forceClose)
        : path_(p), raw_(false), force_(forceClose) {
    }

    /**
     * @brief Advance the command and control cursors together.
     * @return Borrowed controls valid until the next call, or no value at end of input.
     */
    std::optional<Record> Next() {
        if (!raw_) {
            bool end           = v_ == path_.verbs_.size();
            bool explicitClose = !end && path_.verbs_[v_] == ContourPathVerb::CLOSE;
            if (explicitClose ||
                (open_ && force_ && (end || path_.verbs_[v_] == ContourPathVerb::MOVE))) {
                if (!closing_ && path_.pts_[i_ - 1] != edge_[1]) {
                    edge_[0] = path_.pts_[i_ - 1];
                    closing_ = true;
                    return Record{ContourPathVerb::LINE, edge_};
                }
                if (explicitClose) {
                    ++v_;
                }
                open_ = closing_ = false;
                return Record{ContourPathVerb::CLOSE, {}};
            }
            if (!end && path_.verbs_[v_] == ContourPathVerb::MOVE) {
                if (v_ + 1 == path_.verbs_.size()) {
                    return {};
                }
                edge_[1] = path_.pts_[i_];
                open_    = true;
            }
        }
        if (v_ == path_.verbs_.size()) {
            return {};
        }
        auto   verb  = path_.verbs_[v_++];
        int    count = std::array{1, 1, 2, 2, 3, 0}[int(verb)];
        size_t start = i_ - (verb != ContourPathVerb::MOVE && count != 0);
        i_ += count;
        return Record{verb, path_.Points().subspan(start, i_ - start)};
    }
};

}

#endif
