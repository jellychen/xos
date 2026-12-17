/**
 * @file picker-ray-pick.cc
 * @brief Picker ray pick for polygon soup.
 */

#include "picker.h"

#include "soup/soup.h"

namespace XOS::TS {

/**
 * @brief Finds geometry intersected by the picking ray.
 * @param ray Query ray in model coordinates.
 * @return True if the requested operation succeeds.
 */
bool SoupIndexerPicker::RayPick(const XOS::TS::Math3D::Ray& ray) {
    if (!soup_ || soup_->Empty()) {
        return false;
    }

    soup_->CalcFacesVerticesStartIfNeed();

    if (!tree_) {
        return false;
    }

    auto root = tree_->GetRootNode();
    if (nullptr == root) {
        return false;
    }

    if (!ray.Intersect(root->aabb_)) {
        return false;
    }

    soup_picker_.Reset();

    const auto& facesVerticesStart = soup_->FacesVerticesStart();
    const auto& facesVerticesCount = soup_->FacesVerticesCount();

    std::queue<XOS::TS::Math3D::AABB::TreeNode*> nodes;
    nodes.emplace(root);
    while (!nodes.empty()) {
        auto current = nodes.front();
        nodes.pop();
        assert(nullptr != current);

        if (!current->IsLeaf()) {
            int32_t l = current->children_[0];
            int32_t r = current->children_[1];

            if (l >= 0) {
                auto node = tree_->GetNode(l);
                if (node && ray.Intersect(node->aabb_)) {
                    nodes.emplace(node);
                }
            }

            if (r >= 0) {
                auto node = tree_->GetNode(r);
                if (node && ray.Intersect(node->aabb_)) {
                    nodes.emplace(node);
                }
            }
        } else {
            auto faceIndex = current->handle_;
            if (faceIndex >= 0) {
                auto start = facesVerticesStart[faceIndex];
                auto count = facesVerticesCount[faceIndex];
                soup_picker_.PickFace(ray, faceIndex, start, count);
            }
        }
    }

    return soup_picker_.GetFace() >= 0;
}

}
