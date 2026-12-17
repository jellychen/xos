/**
 * @file bvh.cc
 * @brief Bvh for geometry primitives.
 */

#include "bvh.h"

namespace XOS::TS::Math3D::AABB {

/**
 * @brief Max primitives per leaf.
 */
static int constexpr kMaxPrimitivesPerLeaf = 1;

/**
 * @brief Tests whether the geometry is nan.
 * @param v Component value.
 * @return True when the input is nan.
 */
static bool IsNan(float v) {
    return v != v;
}

/**
 * @brief Initializes the BVH from the supplied parameters.
 * @param traversalCost Traversal cost.
 * @param numBins Num bins.
 * @param usesah Whether to usesah.
 */
Bvh::Bvh(float traversalCost, int numBins, bool usesah) {
    traversal_cost_ = traversalCost;
    num_bins_       = numBins;
    usesah_         = usesah;
}

/**
 * @brief Computes the axis-aligned extent of the supplied positions.
 * @return Borrowed bounds reference, valid while the underlying storage is unchanged.
 */
const Box& Bvh::Bounds() const {
    return bounds_;
}

/**
 * @brief Builds the BVH from the current inputs.
 * @param bounds Spatial limits in model coordinates.
 * @param numBounds Num bounds.
 */
void Bvh::Build(const Box* bounds, int numBounds) {
    for (int i = 0; i < numBounds; ++i) {
        bounds_.Grow(bounds[i]);
    }
    BuildImpl(bounds, numBounds);
}

/**
 * @brief Retrieves the height.
 * @return Height.
 */
int Bvh::GetHeight() const {
    return height_;
}

/**
 * @brief Retrieves the indices.
 * @return Borrowed pointer to the indices, valid while its owner retains the storage.
 */
const int* Bvh::GetIndices() const {
    return &packed_indices_[0];
}

/**
 * @brief Retrieves the indices count.
 * @return Number of get indices in the active range.
 */
size_t Bvh::GetIndicesCount() const {
    return packed_indices_.size();
}

/**
 * @brief Retrieves the root of the BVH.
 * @return Borrowed pointer to the root, valid while its owner retains the storage.
 */
const Bvh::Node* Bvh::Root() const {
    return root_;
}

/**
 * @brief Retrieves the node count.
 * @return Number of get node in the active range.
 */
size_t Bvh::GetNodeCount() const {
    return nodecnt_;
}

/**
 * @brief Reports aggregate counts for the current data structure.
 * @param os Destination stream.
 */
void Bvh::PrintStatistics(std::ostream& os) const {
    os << "Class name: "
       << "Bvh\n";
    os << "SAH: " << (usesah_ ? "enabled\n" : "disabled\n");
    os << "SAH bins: " << num_bins_ << "\n";
    os << "Number of triangles: " << indices_.size() << "\n";
    os << "Number of nodes: " << nodecnt_ << "\n";
    os << "Tree height: " << GetHeight() << "\n";
}

/**
 * @brief Builds the impl.
 * @param bounds Spatial limits in model coordinates.
 * @param numBounds Num bounds.
 */
void Bvh::BuildImpl(const Box* bounds, int numBounds) {
    InitNodeAllocator(2 * numBounds - 1);
    std::vector<glm::vec3> centroids(numBounds);
    indices_.resize(numBounds);
    std::iota(indices_.begin(), indices_.end(), 0);
    Box centroidBounds;
    for (size_t i = 0; i < static_cast<size_t>(numBounds); ++i) {
        auto center = bounds[i].GetCenter();
        centroidBounds.Grow(center);
        centroids[i] = center;
    }
    SplitRequest init = {0, numBounds, nullptr, bounds_, centroidBounds, 0, 1};
    BuildNode(init, bounds, &centroids[0], &indices_[0]);
    root_ = &nodes_[0];
}

/**
 * @brief Allocates the node.
 * @return Borrowed pointer to the allocate node, valid while its owner retains the storage.
 */
Bvh::Node* Bvh::AllocateNode() {
    return &nodes_[nodecnt_++];
}

/**
 * @brief Initializes the node allocator.
 * @param maxnum Maxnum.
 */
void Bvh::InitNodeAllocator(size_t maxnum) {
    nodecnt_ = 0;
    nodes_.resize(maxnum);
}

/**
 * @brief Builds the node.
 * @param req Req.
 * @param bounds Spatial limits in model coordinates.
 * @param centroids Centroids.
 * @param primindices Primindices.
 */
void Bvh::BuildNode(
    const Bvh::SplitRequest& req,
    const Box*               bounds,
    const glm::vec3*         centroids,
    int*                     primindices) {
    height_ = std::max(height_, req.level_);

    Node* node    = AllocateNode();
    node->bounds_ = req.bounds_;
    node->index_  = req.index_;

    if (req.numprims_ < 2) {
        node->type_     = LEAF;
        node->startidx_ = static_cast<int>(packed_indices_.size());
        node->numprims_ = req.numprims_;
        for (auto i = 0; i < req.numprims_; ++i) {
            packed_indices_.emplace_back(primindices[req.startidx_ + i]);
        }
    } else {
        /*
         * Choose the maximum extent.
         */
        int   axis   = req.centroid_bounds_.Maxdim();
        float border = req.centroid_bounds_.GetCenter()[axis];

        if (usesah_) {
            SahSplit ss = FindSahSplit(req, bounds, centroids, primindices);
            if (!IsNan(ss.split_)) {
                axis   = ss.dim_;
                border = ss.split_;
                if (req.numprims_ < ss.sah_ && req.numprims_ < kMaxPrimitivesPerLeaf) {
                    node->type_     = LEAF;
                    node->startidx_ = static_cast<int>(packed_indices_.size());
                    node->numprims_ = req.numprims_;
                }

                for (auto i = 0; i < req.numprims_; ++i) {
                    packed_indices_.emplace_back(primindices[req.startidx_ + i]);
                }

                if (req.ptr_) {
                    *req.ptr_ = node;
                }

                return;
            }
        }

        node->type_ = INTERNAL;

        /*
         * Start partitioning and updating extents for children at the same time.
         */
        Box  leftbounds, rightbounds, leftcentroidBounds, rightcentroidBounds;
        int  splitidx = req.startidx_;
        bool near2far = (req.numprims_ + req.startidx_) & 0x1;
        if (req.centroid_bounds_.GetExtents()[axis] > 0.f) {
            auto first = req.startidx_;
            auto last  = req.startidx_ + req.numprims_;
            if (near2far) {
                while (true) {
                    while ((first != last) && centroids[primindices[first]][axis] < border) {
                        leftbounds.Grow(bounds[primindices[first]]);
                        leftcentroidBounds.Grow(centroids[primindices[first]]);
                        ++first;
                    }

                    if (first == last--) {
                        break;
                    }

                    rightbounds.Grow(bounds[primindices[first]]);
                    rightcentroidBounds.Grow(centroids[primindices[first]]);

                    while ((first != last) && centroids[primindices[last]][axis] >= border) {
                        rightbounds.Grow(bounds[primindices[last]]);
                        rightcentroidBounds.Grow(centroids[primindices[last]]);
                        --last;
                    }

                    if (first == last) {
                        break;
                    }

                    leftbounds.Grow(bounds[primindices[last]]);
                    leftcentroidBounds.Grow(centroids[primindices[last]]);

                    std::swap(primindices[first++], primindices[last]);
                }
            } else {
                while (true) {
                    while ((first != last) && centroids[primindices[first]][axis] >= border) {
                        leftbounds.Grow(bounds[primindices[first]]);
                        leftcentroidBounds.Grow(centroids[primindices[first]]);
                        ++first;
                    }

                    if (first == last--) {
                        break;
                    }

                    rightbounds.Grow(bounds[primindices[first]]);
                    rightcentroidBounds.Grow(centroids[primindices[first]]);

                    while ((first != last) && centroids[primindices[last]][axis] < border) {
                        rightbounds.Grow(bounds[primindices[last]]);
                        rightcentroidBounds.Grow(centroids[primindices[last]]);
                        --last;
                    }

                    if (first == last) {
                        break;
                    }

                    leftbounds.Grow(bounds[primindices[last]]);
                    leftcentroidBounds.Grow(centroids[primindices[last]]);

                    std::swap(primindices[first++], primindices[last]);
                }
            }

            splitidx = first;
        }

        if (splitidx == req.startidx_ || splitidx == req.startidx_ + req.numprims_) {
            splitidx = req.startidx_ + (req.numprims_ >> 1);
            for (int i = req.startidx_; i < splitidx; ++i) {
                leftbounds.Grow(bounds[primindices[i]]);
                leftcentroidBounds.Grow(centroids[primindices[i]]);
            }

            for (int i = splitidx; i < req.startidx_ + req.numprims_; ++i) {
                rightbounds.Grow(bounds[primindices[i]]);
                rightcentroidBounds.Grow(centroids[primindices[i]]);
            }
        }

        /*
         * Left request.
         */
        SplitRequest leftrequest = {
            req.startidx_,
            splitidx - req.startidx_,
            &node->lc_,
            leftbounds,
            leftcentroidBounds,
            req.level_ + 1,
            (req.index_ << 1)};

        /*
         * Right request.
         */
        SplitRequest rightrequest = {
            splitidx,
            req.numprims_ - (splitidx - req.startidx_),
            &node->rc_,
            rightbounds,
            rightcentroidBounds,
            req.level_ + 1,
            (req.index_ << 1) + 1};

        {
            /*
             * Put those to stack.
             */
            BuildNode(leftrequest, bounds, centroids, primindices);
        }

        {
            BuildNode(rightrequest, bounds, centroids, primindices);
        }
    }

    if (req.ptr_) {
        *req.ptr_ = node;
    }
}

/**
 * @brief Finds the sah split.
 * @param req Req.
 * @param bounds Spatial limits in model coordinates.
 * @param centroids Centroids.
 * @param primindices Primindices.
 * @return Sah split.
 */
Bvh::SahSplit Bvh::FindSahSplit(
    const Bvh::SplitRequest& req,
    const Box*               bounds,
    const glm::vec3*         centroids,
    int*                     primindices) const {
    /*
     * SAH implementation calc centroids histogram.
     */

    /*
     * Moving split bin index.
     */
    int splitidx = -1;

    float    sah = std::numeric_limits<float>::max();
    SahSplit split;
    split.dim_   = 0;
    split.split_ = std::numeric_limits<float>::quiet_NaN();

    /*
     * Put NaN sentinel as split border PerformObjectSplit simply splits in half in this case.
     */
    glm::vec3 centroidExtents = req.centroid_bounds_.GetExtents();
    if (glm::dot(centroidExtents, centroidExtents) == 0.f) {
        return split;
    }

    /**
     * @brief Bin has bbox and occurrence count.
     */
    struct Bin {
        /**
         * @brief Axis-aligned limits of the geometry.
         */
        Box bounds_;

        /**
         * @brief Number of stored elements.
         */
        int count_;
    };

    /*
     * Keep bins for each dimension.
     */
    std::vector<Bin> bins[3];
    bins[0].resize(num_bins_);
    bins[1].resize(num_bins_);
    bins[2].resize(num_bins_);

    /*
     * Precompute inverse parent area.
     */
    float invarea = 1.f / req.bounds_.SurfaceArea();

    /*
     * Precompute min point.
     */
    glm::vec3 rootmin = req.centroid_bounds_.GetMin();

    /*
     * Evaluate all dimensions.
     */
    for (int axis = 0; axis < 3; ++axis) {
        float rootminc = rootmin[axis];

        /*
         * Range for histogram.
         */
        float centroidRng    = centroidExtents[axis];
        float invcentroidRng = 1.f / centroidRng;

        if (0.0f == centroidRng) {
            continue;
        }

        for (int i = 0; i < num_bins_; ++i) {
            bins[axis][i].count_  = 0;
            bins[axis][i].bounds_ = Box();
        }

        /*
         * Calc primitive refs histogram.
         */
        for (int i = req.startidx_; i < req.startidx_ + req.numprims_; ++i) {
            int idx    = primindices[i];
            int binidx = (int)std::min<float>(
                static_cast<float>(num_bins_) *
                    ((centroids[idx][axis] - rootminc) * invcentroidRng),
                static_cast<float>(num_bins_ - 1));
            ++bins[axis][binidx].count_;
            bins[axis][binidx].bounds_.Grow(bounds[idx]);
        }

        std::vector<Box> rightbounds(num_bins_ - 1);

        /*
         * Start with 1-bin right box.
         */
        Box rightbox;
        for (int i = num_bins_ - 1; i > 0; --i) {
            rightbox.Grow(bins[axis][i].bounds_);
            rightbounds[i - 1] = rightbox;
        }

        Box leftbox;
        int leftcount  = 0;
        int rightcount = req.numprims_;

        /*
         * Start best SAH search i is current split candidate (split between i and i + 1).
         */
        float sahtmp = 0.f;
        for (int i = 0; i < num_bins_ - 1; ++i) {
            leftbox.Grow(bins[axis][i].bounds_);
            leftcount += bins[axis][i].count_;
            rightcount -= bins[axis][i].count_;

            /*
             * Compute SAH.
             */
            sahtmp = traversal_cost_ + (leftcount * leftbox.SurfaceArea() +
                                        rightcount * rightbounds[i].SurfaceArea()) *
                                           invarea;

            if (sahtmp < sah) {
                split.dim_ = axis;
                splitidx   = i;
                split.sah_ = sah = sahtmp;
            }
        }
    }

    /*
     * Choose split plane.
     */
    if (splitidx != -1) {
        split.split_ =
            (rootmin[split.dim_]) + (splitidx + 1) * (centroidExtents[split.dim_] / num_bins_);
    }

    return split;
}

}
