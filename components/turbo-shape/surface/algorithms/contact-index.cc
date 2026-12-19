/**
 * @file contact-index.cc
 * @brief Reuses contact results only for identical polygons in a checked surface version.
 */

#include "contact-index.h"

#include "base/math/spatial/triangle-contact.h"
#include "base/parallel/parallel.h"

#include <algorithm>
#include <atomic>

namespace XOS::TS::Surface::Detail {

/**
 * @brief Compares each live face with the exact coordinates and ordered corners of the source.
 * @param candidate Version whose topology has already passed the independent fan and ring audit.
 * @return Reuse mask covering deleted slots and both old and new face ranges.
 */
std::vector<unsigned char> ContactIndex::Unchanged(const Mesh& candidate) const {
    std::vector<unsigned char> same(std::max(source_->FacesSize(), candidate.FacesSize()));
    const auto                 common = std::min(source_->FacesSize(), candidate.FacesSize());
    Base::ParallelFor(common, 1024, [&](size_t i) {
        const Face face(i);
        if (candidate.IsDeleted(face) || source_->IsDeleted(face)) {
            return;
        }

        /*
         * Matching handle numbers alone would miss position edits and slot
         * reuse. Check the same starting corner as well as the winding so
         * the tessellator must select exactly the same internal diagonals.
         */
        const auto first = source_->GetHalfedge(face), start = candidate.GetHalfedge(face);
        auto       old = first, current = start;
        do {
            const auto v = candidate.ToVertex(current);
            if (source_->ToVertex(old) != v) {
                return;
            }
            const auto& a = source_->GetPosition(v);
            const auto& b = candidate.GetPosition(v);
            if (a[0] != b[0] || a[1] != b[1] || a[2] != b[2]) {
                return;
            }
            old     = source_->NextHalfedge(old);
            current = candidate.NextHalfedge(current);
        } while (old != first && current != start);
        same[i] = old == first && current == start;
    });
    return same;
}

/**
 * @brief Pairs new triangles with all retained triangles whose boxes may intersect them.
 * @param candidate Version providing positions for both sides of every comparison.
 * @param unchanged Exact face equivalence mask from this version and source.
 * @param changed Triangles of every modified or newly added polygon.
 * @param bounds Tight bounds aligned to changed.
 * @param pairs Optional destination for all conflicting owners.
 * @return False when early exit was requested and a conflict was detected.
 */
bool ContactIndex::CheckChanges(
    const Mesh&                              candidate,
    std::span<const unsigned char>           unchanged,
    std::span<const ContactTriangle>         changed,
    std::span<const XOS::TS::Detail::Bounds> bounds,
    std::vector<FacePair>*                   pairs) const {
    constexpr size_t                   kBatch = 128;
    const auto                         count  = (changed.size() + kBatch - 1) / kBatch;
    std::vector<std::vector<FacePair>> reports(pairs ? count : 0);
    std::atomic<bool>                  valid{true};
    const auto                         read = [&](Vertex v) {
        const auto& p = candidate.GetPosition(v);
        return glm::dvec3(p[0], p[1], p[2]);
    };

    /*
     * Never read positions of removed faces through the old index. Give
     * each batch exclusive output and merge in slot order after joining.
     */
    Base::ParallelFor(count, 1, [&](size_t batch) {
        const auto end = std::min(changed.size(), (batch + 1) * kBatch);
        for (size_t i = batch * kBatch; i < end && valid.load(std::memory_order_relaxed); ++i) {
            tree_.Overlap(bounds[i], 0, [&](size_t j) {
                const auto& other = triangles_[j];
                if (!unchanged[other.owner_.Index()] ||
                    !XOS::TS::Detail::TriangleContact::InvalidContact(changed[i], other, read)) {
                    return;
                }
                if (!pairs) {
                    valid.store(false, std::memory_order_relaxed);
                    return;
                }
                const auto a = changed[i].owner_, b = other.owner_;
                reports[batch].push_back({std::min(a, b), std::max(a, b)});
            });
        }
    });
    for (const auto& batch : reports) {
        pairs->insert(pairs->end(), batch.begin(), batch.end());
    }
    return valid.load(std::memory_order_relaxed);
}

}
