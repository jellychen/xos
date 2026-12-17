/**
 * @file bvh-split.cc
 * @brief Bvh split for geometry primitives.
 */

#include "bvh-split.h"

#include "spatial-bin.h"

namespace XOS::TS::Math3D::AABB {

/**
 * @brief Initializes the BVH split from the supplied parameters.
 * @param traversalCost Traversal cost.
 * @param numBins Num bins.
 * @param maxSplitDepth Max split depth.
 * @param minOverlap Min overlap.
 * @param extraRefsBudget Extra refs budget.
 */
BvhSplit::BvhSplit(
    float traversalCost,
    int   numBins,
    int   maxSplitDepth,
    float minOverlap,
    float extraRefsBudget)
    : Bvh(traversalCost, numBins, true) {
    max_split_depth_   = maxSplitDepth;
    min_overlap_       = minOverlap;
    extra_refs_budget_ = extraRefsBudget;
}

/**
 * @brief Builds the impl.
 * @param bounds Spatial limits in model coordinates.
 * @param numBounds Num bounds.
 */
void BvhSplit::BuildImpl(const Box* bounds, int numBounds) {
    PrimRefArray primrefs(numBounds);

    /*
     * Keep centroids to speed up partitioning.
     */
    std::vector<glm::vec3> centroids(numBounds);
    Box                    centroidBounds;
    for (auto i = 0; i < numBounds; ++i) {
        auto center = bounds[i].GetCenter();
        primrefs[i] = PrimRef{bounds[i], center, i};
        centroidBounds.Grow(center);
    }

    num_nodes_for_regular_ = (2 * numBounds - 1);
    num_nodes_required_    = (int)(num_nodes_for_regular_ * (1.f + extra_refs_budget_));
    InitNodeAllocator(num_nodes_required_);
    SplitRequest init = {0, numBounds, nullptr, bounds_, centroidBounds, 0, 1};

    /*
     * Start from the top.
     */
    BuildNode(init, primrefs);
}

/**
 * @brief Builds the node.
 * @param req Req.
 * @param primrefs Primrefs.
 */
void BvhSplit::BuildNode(BvhSplit::SplitRequest& req, BvhSplit::PrimRefArray& primrefs) {
    /*
     * Update current height.
     */
    height_ = std::max(height_, req.level_);

    /*
     * Allocate new node.
     */
    Node* node    = AllocateNode();
    node->bounds_ = req.bounds_;
    node->index_  = req.index_;

    if (req.numprims_ < 4) {
        node->type_     = LEAF;
        node->startidx_ = (int)packed_indices_.size();
        node->numprims_ = req.numprims_;
        for (int i = req.startidx_; i < req.startidx_ + req.numprims_; ++i) {
            packed_indices_.emplace_back(primrefs[i].idx_);
        }
    } else {
        node->type_ = INTERNAL;

        /*
         * Choose the maximum extent.
         */
        int   axis   = req.centroid_bounds_.Maxdim();
        float border = req.centroid_bounds_.GetCenter()[axis];

        SahSplit os = FindObjectSahSplit(req, primrefs);
        SahSplit ss;
        auto     splitType = SplitType::OBJECT;

        /*
         * Only use split if 1. Maximum depth is not exceeded 2. We found spatial split 3. It is
         * better than object split 4. Object split is not good enought (too much overlap) 5. Our
         * node budget still allows us to split references.
         */
        if (req.level_ < max_split_depth_ && nodecnt_ < num_nodes_required_ &&
            os.overlap_ > min_overlap_) {
            ss = FindSpatialSahSplit(req, primrefs);
            if (!isnan(ss.split_) && ss.sah_ < os.sah_) {
                splitType = SplitType::SPATIAL;
            }
        }

        if (splitType == SplitType::SPATIAL) {
            size_t elems = req.startidx_ + req.numprims_ * 2;
            if (primrefs.size() < elems) {
                primrefs.resize(elems);
            }

            /*
             * Split prim refs and add extra refs to request.
             */
            int extraRefs = 0;
            SplitPrimRefs(ss, req, primrefs, extraRefs);
            req.numprims_ += extraRefs;
            border = ss.split_;
            axis   = ss.dim_;
        } else {
            border = !isnan(os.split_) ? os.split_ : border;
            axis   = !isnan(os.split_) ? os.dim_ : axis;
        }

        /*
         * Start partitioning and updating extents for children at the same time.
         */
        Box  leftbounds, rightbounds, leftcentroidBounds, rightcentroidBounds;
        int  splitidx = req.startidx_;
        bool near2far = (req.numprims_ + req.startidx_) & 0x1;

        bool (*cmpl)(float, float)  = [](float a, float b) -> bool { return a < b; };
        bool (*cmpge)(float, float) = [](float a, float b) -> bool { return a >= b; };
        auto cmp1                   = near2far ? cmpl : cmpge;
        auto cmp2                   = near2far ? cmpge : cmpl;

        if (req.centroid_bounds_.GetExtents()[axis] > 0.f) {
            auto first = req.startidx_;
            auto last  = req.startidx_ + req.numprims_;

            while (true) {
                while ((first != last) && cmp1(primrefs[first].center_[axis], border)) {
                    leftbounds.Grow(primrefs[first].bounds_);
                    leftcentroidBounds.Grow(primrefs[first].center_);
                    ++first;
                }

                if (first == last--) {
                    break;
                }

                rightbounds.Grow(primrefs[first].bounds_);
                rightcentroidBounds.Grow(primrefs[first].center_);

                while ((first != last) && cmp2(primrefs[last].center_[axis], border)) {
                    rightbounds.Grow(primrefs[last].bounds_);
                    rightcentroidBounds.Grow(primrefs[last].center_);
                    --last;
                }

                if (first == last) {
                    break;
                }

                leftbounds.Grow(primrefs[last].bounds_);
                leftcentroidBounds.Grow(primrefs[last].center_);

                std::swap(primrefs[first++], primrefs[last]);
            }

            splitidx = first;
        }

        if (splitidx == req.startidx_ || splitidx == req.startidx_ + req.numprims_) {
            splitidx = req.startidx_ + (req.numprims_ >> 1);
            for (int i = req.startidx_; i < splitidx; ++i) {
                leftbounds.Grow(primrefs[i].bounds_);
                leftcentroidBounds.Grow(primrefs[i].center_);
            }

            for (int i = splitidx; i < req.startidx_ + req.numprims_; ++i) {
                rightbounds.Grow(primrefs[i].bounds_);
                rightcentroidBounds.Grow(primrefs[i].center_);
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

        /*
         * The end of the array to partition.
         */
        {
            BuildNode(rightrequest, primrefs);
        }

        {
            /*
             * Put those to stack.
             */
            BuildNode(leftrequest, primrefs);
        }
    }

    if (req.ptr_) {
        *req.ptr_ = node;
    }
}

/**
 * @brief Finds the object sah split.
 * @param req Req.
 * @param refs Refs.
 * @return Object sah split.
 */
BvhSplit::SahSplit BvhSplit::FindObjectSahSplit(const SplitRequest& req, const PrimRefArray& refs)
    const {
    /*
     * SAH implementation calc centroids histogram moving split bin index.
     */
    int splitidx = -1;

    auto     sah = std::numeric_limits<float>::max();
    SahSplit split;
    split.dim_   = 0;
    split.split_ = std::numeric_limits<float>::quiet_NaN();
    split.sah_   = sah;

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
    auto invarea = 1.f / req.bounds_.SurfaceArea();

    /*
     * Precompute min point.
     */
    auto rootmin = req.centroid_bounds_.GetMin();

    /*
     * Evaluate all dimensions.
     */
    for (int axis = 0; axis < 3; ++axis) {
        float rootminc = rootmin[axis];

        /*
         * Range for histogram.
         */
        auto centroidRng    = centroidExtents[axis];
        auto invcentroidRng = 1.f / centroidRng;

        if (centroidRng == 0.f) {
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
            auto idx    = i;
            auto binidx = (int)std::min<float>(
                static_cast<float>(num_bins_) *
                    ((refs[idx].center_[axis] - rootminc) * invcentroidRng),
                static_cast<float>(num_bins_ - 1));
            ++bins[axis][binidx].count_;
            bins[axis][binidx].bounds_.Grow(refs[idx].bounds_);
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
                sah        = sahtmp;

                Box intersection = leftbox;
                intersection.Intersects(rightbounds[i]);
                split.overlap_ = intersection.SurfaceArea() * invarea;
            }
        }
    }

    /*
     * Choose split plane.
     */
    if (splitidx != -1) {
        split.split_ =
            rootmin[split.dim_] + (splitidx + 1) * (centroidExtents[split.dim_] / num_bins_);
        split.sah_ = sah;
    }

    return split;
}

/**
 * @brief Finds the spatial sah split.
 * @param req Req.
 * @param refs Refs.
 * @return Spatial sah split.
 */
BvhSplit::SahSplit BvhSplit::FindSpatialSahSplit(const SplitRequest& req, const PrimRefArray& refs)
    const {
    /*
     * SAH implementation calc centroids histogram.
     */
    int const kNumBins = 128;

    auto     sah = std::numeric_limits<float>::max();
    SahSplit split;
    split.dim_   = 0;
    split.split_ = std::numeric_limits<float>::quiet_NaN();
    split.sah_   = sah;

    /*
     * Extents.
     */
    glm::vec3 extents = req.bounds_.GetExtents();
    auto      invarea = 1.f / req.bounds_.SurfaceArea();

    if (glm::dot(extents, extents) == 0.f) {
        return split;
    }

    /*
     * Bin has start and exit counts + bounds.
     */
    SpatialBin bins[3][kNumBins];

    /*
     * Prepcompute some useful stuff.
     */
    glm::vec3 origin     = req.bounds_.GetMin();
    glm::vec3 binsize    = req.bounds_.GetExtents() * (1.f / kNumBins);
    glm::vec3 invbinsize = glm::vec3(1.f / binsize.x, 1.f / binsize.y, 1.f / binsize.z);

    for (int axis = 0; axis < 3; ++axis) {
        for (int i = 0; i < kNumBins; ++i) {
            bins[axis][i].bounds_ = Box();
            bins[axis][i].enter_  = 0;
            bins[axis][i].exit_   = 0;
        }
    }

    for (int i = req.startidx_; i < req.startidx_ + req.numprims_; ++i) {
        PrimRef const& primref(refs[i]);

        /*
         * Determine starting bin for this primitive.
         */
        auto firstbin = glm::clamp(
            (primref.bounds_.GetMin() - origin) * invbinsize,
            glm::vec3(0, 0, 0),
            glm::vec3(kNumBins - 1, kNumBins - 1, kNumBins - 1));

        /*
         * Determine finishing bin.
         */
        auto lastbin = glm::clamp(
            (primref.bounds_.GetMax() - origin) * invbinsize,
            firstbin,
            glm::vec3(kNumBins - 1, kNumBins - 1, kNumBins - 1));

        for (int axis = 0; axis < 3; ++axis) {
            /*
             * Skip in case of a degenerate dimension.
             */
            if (extents[axis] == 0.f) {
                continue;
            }

            /*
             * Break the prim into bins.
             */
            auto tempref = primref;

            for (int j = (int)firstbin[axis]; j < (int)lastbin[axis]; ++j) {
                PrimRef leftref, rightref;

                /*
                 * Split primitive ref into left and right.
                 */
                float splitval = origin[axis] + binsize[axis] * (j + 1);
                if (SplitPrimRef(tempref, axis, splitval, leftref, rightref)) {
                    bins[axis][j].bounds_.Grow(leftref.bounds_);

                    /*
                     * Save right to add part of it into the next bin.
                     */
                    tempref = rightref;
                }
            }

            bins[axis][(int)lastbin[axis]].bounds_.Grow(tempref.bounds_);

            /*
             * Adjust enter & exit counters.
             */
            bins[axis][(int)firstbin[axis]].enter_++;
            bins[axis][(int)lastbin[axis]].exit_++;
        }
    }

    /*
     * Prepare moving window data.
     */
    Box rightbounds[kNumBins - 1];
    split.sah_ = std::numeric_limits<float>::max();

    for (int axis = 0; axis < 3; ++axis) {
        /*
         * Skip if the extent is degenerate in that direction.
         */
        if (extents[axis] == 0.f) {
            continue;
        }

        /*
         * Start with 1-bin right box.
         */
        Box rightbox;
        for (int i = kNumBins - 1; i > 0; --i) {
            rightbox.Merge(bins[axis][i].bounds_);
            rightbounds[i - 1] = rightbox;
        }

        Box leftbox;
        int leftcount  = 0;
        int rightcount = req.numprims_;

        /*
         * Start moving border to the right.
         */
        for (int i = 1; i < kNumBins; ++i) {
            /*
             * New left box.
             */
            leftbox.Grow(bins[axis][i - 1].bounds_);

            /*
             * New left box count.
             */
            leftcount += bins[axis][i - 1].enter_;

            /*
             * Adjust right box.
             */
            rightcount -= bins[axis][i - 1].exit_;

            /*
             * Calc SAH.
             */
            float sah = traversal_cost_ + (leftbox.SurfaceArea() * leftcount +
                                           rightbounds[i - 1].SurfaceArea() * rightcount) *
                                              invarea;

            /*
             * Update SAH if it is needed.
             */
            if (sah < split.sah_) {
                split.sah_   = sah;
                split.dim_   = axis;
                split.split_ = origin[axis] + binsize[axis] * (float)i;

                /*
                 * For spatial split overlap is zero by design.
                 */
                split.overlap_ = 0.f;
            }
        }
    }

    return split;
}

/**
 * @brief Splits the prim refs.
 * @param split Split.
 * @param req Req.
 * @param refs Refs.
 * @param extraRefs Extra refs.
 */
void BvhSplit::SplitPrimRefs(
    const BvhSplit::SahSplit& split,
    const SplitRequest&       req,
    PrimRefArray&             refs,
    int&                      extraRefs) {
    int appendprims = req.numprims_;

    /*
     * Split refs if any of them require to be split.
     */
    for (int i = req.startidx_; i < req.startidx_ + req.numprims_; ++i) {
        assert(static_cast<size_t>(req.startidx_ + appendprims) < refs.size());

        PrimRef leftref, rightref;
        if (SplitPrimRef(refs[i], split.dim_, split.split_, leftref, rightref)) {
            refs[i] = leftref;

            /*
             * Append right one at the end.
             */
            refs[req.startidx_ + appendprims++] = rightref;
        }
    }

    extraRefs = appendprims - req.numprims_;
}

/**
 * @brief Splits the prim ref.
 * @param ref Referenced value.
 * @param axis Axis used for the operation.
 * @param split Split.
 * @param leftref Leftref.
 * @param rightref Rightref.
 * @return True if the requested operation succeeds.
 */
bool BvhSplit::SplitPrimRef(
    const BvhSplit::PrimRef& ref,
    int                      axis,
    float                    split,
    PrimRef&                 leftref,
    PrimRef&                 rightref) const {
    /*
     * Start with left and right refs equal to original ref.
     */
    leftref.idx_ = rightref.idx_ = ref.idx_;
    leftref.bounds_ = rightref.bounds_ = ref.bounds_;

    /*
     * Only split if split value is within our bounds range.
     */
    if (split > ref.bounds_.GetMin()[axis] && split < ref.bounds_.GetMax()[axis]) {
        /*
         * Trim left box on the right.
         */
        leftref.bounds_.RefMax()[axis] = split;

        /*
         * Trim right box on the left.
         */
        rightref.bounds_.RefMin()[axis] = split;
        return true;
    }

    return false;
}

/**
 * @brief Reports aggregate counts for the current data structure.
 * @param os Destination stream.
 */
void BvhSplit::PrintStatistics(std::ostream& os) const {
    size_t numTriangles = (num_nodes_for_regular_ + 1) / 2;
    size_t numRefs      = packed_indices_.size();
    os << "Class name: "
       << "SplitBvh\n";
    os << "SAH: "
       << "enabled (forced)\n";
    os << "SAH bins: " << num_bins_ << "\n";
    os << "Max split depth: " << max_split_depth_ << "\n";
    os << "Min node overlap: " << min_overlap_ << "\n";
    os << "Number of triangles: " << numTriangles << "\n";
    os << "Number of triangle refs: " << numRefs << "\n";
    os << "Ref duplication: " << ((float)(numRefs - numTriangles) / numTriangles) * 100.f << "%\n";
    os << "Number of nodes: " << nodecnt_ << "\n";
    os << "Number of nodes in corresponding non-split BVH: " << num_nodes_for_regular_ << "\n";
    os << "Node overhead: "
       << ((float)(nodecnt_ - num_nodes_for_regular_) / num_nodes_for_regular_) * 100.f << "%\n";
    os << "Tree height: " << GetHeight() << "\n";
}

/**
 * @brief Allocates the node.
 * @return Borrowed pointer to the allocate node, valid while its owner retains the storage.
 */
BvhSplit::Node* BvhSplit::AllocateNode() {
    if (nodecnt_ - num_nodes_archived_ >= num_nodes_for_regular_) {
        node_archive_.emplace_back(std::move(nodes_));
        num_nodes_archived_ += num_nodes_for_regular_;
        nodes_ = std::vector<Node>(num_nodes_for_regular_);
    }

    return &nodes_[nodecnt_++ - num_nodes_archived_];
}

/**
 * @brief Initializes the node allocator.
 * @param maxnum Maxnum.
 */
void BvhSplit::InitNodeAllocator(size_t maxnum) {
    node_archive_.clear();
    nodecnt_ = 0;
    nodes_.resize(maxnum);

    root_ = &nodes_[0];
}

}
