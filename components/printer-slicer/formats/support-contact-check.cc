/**
 * @file
 * @brief Checks roof contacts against the actual deposition segments returned to the caller.
 */

#include "support-contact-check.h"

#include "../geometry/segment-distance.h"

#include <cmath>
#include <map>
#include <optional>

namespace XOS::PrinterSlicer::Detail {

/**
 * @brief Tests each support bead only against contact points inside its Y extent.
 * @param layers Print job under inspection.
 * @param roof Destination layer index.
 * @param firstEmpty First empty layer in a deposition gap, or the job size.
 * @param rings Borrowed upper contour index when already built by the exporter.
 * @return True if all contact records match both the model and supporting material.
 */
bool CheckSupportContacts(
    std::span<const Layer> layers,
    std::size_t            roof,
    std::size_t            firstEmpty,
    const RingIndex*       rings) {
    const auto& layer    = layers[roof];
    const auto& contacts = layer.support_contacts_;
    const bool  gap      = firstEmpty != layers.size();
    if (contacts.empty() || layer.contours_.empty()) {
        return false;
    }
    if (gap && (firstEmpty == 0 ||
                std::any_of(layer.paths_.begin(), layer.paths_.end(), [](const Toolpath& path) {
                    return path.role_ == PathRole::SUPPORT ||
                           path.role_ == PathRole::SUPPORT_INTERFACE;
                }))) {
        return false;
    }
    std::optional<RingIndex> owned;
    if (!rings) {
        owned.emplace(layer.contours_);
        rings = &*owned;
    }
    std::vector<bool>                               islands(layer.contours_.size());
    std::map<std::size_t, std::vector<std::size_t>> planes;
    for (std::size_t i = 0; i < contacts.size(); ++i) {
        const auto& contact = contacts[i];
        if (!std::isfinite(contact.sampled_.x) || !std::isfinite(contact.sampled_.y) ||
            !std::isfinite(contact.position_.x) || !std::isfinite(contact.position_.y) ||
            contact.support_layer_ >= roof || contact.sampled_.z != layer.bottom_z_ ||
            (gap && contact.support_layer_ != firstEmpty - 1)) {
            return false;
        }
        const auto island = rings->FindIsland(contact.position_);
        if (island == kNoContour) {
            return false;
        }
        islands[island] = true;
        planes[contact.support_layer_].push_back(i);
    }
    if (gap) {
        for (std::size_t i = 0; i < islands.size(); ++i) {
            if (!layer.contours_[i].hole_ && !islands[i]) {
                return false;
            }
        }
    }
    std::vector<bool> covered(contacts.size());
    const auto        y = [&](std::size_t i) { return contacts[i].position_.y; };
    for (auto& [plane, ids] : planes) {
        std::ranges::sort(ids, {}, y);
        auto remaining = ids.size();
        for (const auto& path : layers[plane].paths_) {
            if (path.role_ != PathRole::SUPPORT && path.role_ != PathRole::SUPPORT_INTERFACE) {
                continue;
            }
            for (std::size_t j = 0; j < path.SegmentCount(); ++j) {
                const auto   a = path.points_[j], b = path.points_[(j + 1) % path.points_.size()];
                const double radius = 0.5 * path.SegmentWidth(j);
                const auto   low = glm::min(a, b) - radius, high = glm::max(a, b) + radius;
                for (auto it = std::ranges::lower_bound(ids, low.y, {}, y);
                     it != ids.end() && y(*it) <= high.y;
                     ++it) {
                    const auto point = contacts[*it].position_;
                    if (!covered[*it] && point.x >= low.x && point.x <= high.x &&
                        PointDistanceSquared(point, a, b) <= radius * radius) {
                        covered[*it] = true;
                        --remaining;
                    }
                }
            }
            if (!remaining) {
                break;
            }
        }
        if (remaining) {
            return false;
        }
    }
    return true;
}

}
