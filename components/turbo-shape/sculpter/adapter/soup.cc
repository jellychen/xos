/**
 * @file soup.cc
 * @brief Direct packed polygon exchange. No intermediate halfedge mesh or tessellation.
 */
#include "sculpter/sculpter.h"
#include "soup/soup.h"
#include "sculpter/stroke/batch.h"
#include <unordered_map>
#include <algorithm>
#include <stdexcept>

namespace XOS::TS::Sculpter {
namespace {
using Detail::Rings;

/**
 * @brief Order one disjoint incidence range without a global neighbor table.
 * @details A validated fan is a cycle or a single path. Preserve the first
 * input wedge on cycles, and start at the outgoing end of an open path.
 */
void OrderFan(Rings& table, size_t vertex) {
    using Index      = Rings::Index;
    const auto begin = table.offsets_[vertex], end = table.offsets_[vertex + 1];
    if (begin == end) {
        return;
    }
    auto&      data  = table.fans_;
    const bool open  = !data[begin].first.IsValid();
    const auto first = begin + unsigned(open);
    const auto to    = [&](Index i) { return table.ToVertex(data[i]).Index(); };
    const auto tail  = [&](Index i) {
        return table.ToVertex(table.Prev(table.Prev(data[i]))).Index();
    };
    // Short fans are faster to scan in place. Use a sparse lookup at poles
    // so a single high-valence vertex does not incur a quadratic search.
    const bool                       pole = end - first > 24;
    std::unordered_map<Index, Index> slots;
    if (pole) {
        slots.reserve(end - first);
        for (auto i = first; i < end; ++i) {
            slots.emplace(to(i), i);
        }
    }
    const auto find = [&](Index id, Index from) {
        if (pole) {
            const auto it = slots.find(id);
            return it == slots.end() ? end : it->second;
        }
        while (from < end && to(from) != id) {
            ++from;
        }
        return from;
    };
    auto next = to(first);
    if (open) {
        Index missing = Surface::kMaxIndex, ends = 0;
        for (auto i = first; i < end; ++i) {
            const auto left = tail(i);
            ends ^= to(i) ^ left;
            if (find(left, first) == end) {
                missing = left;
            }
        }
        if (missing == Surface::kMaxIndex) {
            throw std::invalid_argument("Invalid sculpt rim");
        }
        data[begin].second = missing;
        next               = ends ^ missing;
    }
    const auto start = next;
    for (auto i = first; i < end; ++i) {
        const auto id = find(next, i);
        if (id < i || id == end) {
            throw std::invalid_argument("Disconnected sculpt fan");
        }
        if (i != id) {
            if (pole) {
                slots.at(to(i)) = id;
                slots.at(next)  = i;
            }
            std::swap(data[i], data[id]);
        }
        next = tail(i);
    }
    if (next != (open ? data[begin].second : start)) {
        throw std::invalid_argument("Broken sculpt fan");
    }
}

/**
 * @brief Import ordered face corners and build their vertex-to-corner inverse.
 * @param soup Validated packed polygon mesh.
 * @return Fixed topology, including any boundary links.
 */
std::shared_ptr<const Rings> ReadRings(const Soup& soup) {
    const auto sizes   = soup.FacesVerticesCount().View();
    const auto starts  = soup.FacesVerticesStart().View();
    const auto indices = soup.FacesIndices().View();
    auto       r       = std::make_shared<Rings>();
    r->live_           = soup.Vertices().Count();
    if (indices.size() + r->live_ >= Surface::kMaxIndex) {
        throw std::length_error("Too many sculpt corners");
    }
    r->deleted_.resize(r->live_);
    r->offsets_.resize(r->live_ + 1);
    // On a manifold each interior neighbor occurs twice, and each of
    // the two distinct rim neighbors occurs once. XOR cancels the pairs.
    std::vector<Rings::Index> cursors(r->live_);
    r->faces_.reserve(sizes.size() + 1);
    r->corners_.reserve(indices.size());
    for (size_t i = 0; i < sizes.size(); ++i) {
        const auto first = r->corners_.size();
        r->faces_.push_back(first);
        const auto ring     = indices.subspan(starts.empty() ? first : starts[i], sizes[i]);
        auto       previous = ring.back();
        for (size_t j = 0; j < ring.size(); ++j) {
            const auto id   = ring[j];
            const auto next = j + 1 == ring.size() ? ring.front() : ring[j + 1];
            cursors[id] ^= previous ^ next;
            previous = id;
            r->corners_.emplace_back(id);
            ++r->offsets_[id + 1];
        }
    }
    r->faces_.push_back(r->corners_.size());
    for (size_t v = 0; v < r->live_; ++v) {
        cursors[v] = r->offsets_[v] + unsigned(cursors[v] != 0);
        r->offsets_[v + 1] += cursors[v];
    }
    r->fans_.resize(r->offsets_.back());
    for (size_t i = 0; i < sizes.size(); ++i) {
        const auto end = r->faces_[i + 1];
        for (auto j = r->faces_[i]; j < end; ++j) {
            const auto v           = r->corners_[j].Index();
            r->fans_[cursors[v]++] = {Surface::Face(i), j + 1 == end ? r->faces_[i] : j + 1};
        }
    }
    Detail::SculptFor(r->live_, 1024, [&](size_t v) { OrderFan(*r, v); });
    r->BuildStencils();
    return r;
}
}

Session::Session(const Soup& soup, size_t historyLimit) : limit_(historyLimit) {
    const auto count = soup.Vertices().Count();
    const auto valid = [](size_t n, size_t expected) { return n == 0 || n == expected; };
    if (!valid(soup.VerticesColor().Count(), count) || !valid(soup.VerticesUv().Count(), count) ||
        !valid(soup.FacesVerticesUv().Count(), soup.FacesIndices().Count()) ||
        !soup.IsManifoldSurface()) {
        throw std::invalid_argument("Invalid sculpt Soup or attributes");
    }
    auto frame    = std::make_shared<Detail::SculptMesh>();
    frame->rings_ = ReadRings(soup);
    frame->positions_.reserve(count);
    for (const auto& p : soup.Vertices().View()) {
        frame->positions_.push_back(Surface::Point(p.x, p.y, p.z));
    }
    frame->positions_.BuildAccessAccelerator();
    auto attrs = std::make_shared<Soup>();
    if (!soup.VerticesColor().Empty()) {
        frame->colors_.reserve(count);
        for (const auto& c : soup.VerticesColor().View()) {
            if (!Detail::IsFinite(glm::dvec3(c))) {
                throw std::invalid_argument("Invalid vertex color");
            }
            frame->colors_.push_back(c);
        }
    }
    attrs->VerticesUv() = soup.VerticesUv();
    if (!soup.FacesVerticesUv().Empty()) {
        auto& uv = attrs->FacesVerticesUv();
        uv.Resize(frame->rings_->corners_.size());
        const auto  starts  = soup.FacesVerticesStart().View();
        const auto& offsets = frame->rings_->faces_;
        for (size_t i = 0; i + 1 < offsets.size(); ++i) {
            const auto src = starts.empty() ? offsets[i] : starts[i];
            std::copy_n(
                soup.FacesVerticesUv().View().begin() + src,
                offsets[i + 1] - offsets[i],
                uv.View().begin() + offsets[i]);
        }
    }
    attributes_ = std::move(attrs);
    native_ = initial_ = std::move(frame);
    footprint_.changed_bits_.resize((count + 63) / 64);
    published_tree_ = std::make_shared<Detail::VertexTree>(*native_);
}

std::shared_ptr<Soup> Session::ToSoup() const {
    const auto frame = Geometry();
    if (!frame) {
        return {};
    }
    // Normals are derived data. Do not attach stale normals from before the stroke.
    auto out = std::make_shared<Soup>(*attributes_);
    out->Vertices().Resize(frame->VerticesSize());
    for (size_t i = 0; i < frame->VerticesSize(); ++i) {
        const auto& p             = frame->positions_[i];
        out->Vertices().View()[i] = {float(p[0]), float(p[1]), float(p[2])};
    }
    if (frame->colors_.size()) {
        out->VerticesColor().Resize(frame->VerticesSize());
        for (size_t i = 0; i < frame->VerticesSize(); ++i) {
            out->VerticesColor().View()[i] = frame->colors_.Ref(i);
        }
    }
    const auto& rings = *frame->rings_;
    out->FacesIndices().Resize(rings.corners_.size());
    out->FacesVerticesStart().Resize(frame->FacesSize());
    out->FacesVerticesCount().Resize(frame->FacesSize());
    for (size_t i = 0; i < rings.corners_.size(); ++i) {
        out->FacesIndices().View()[i] = rings.corners_[i].Index();
    }
    for (size_t i = 0; i < frame->FacesSize(); ++i) {
        out->FacesVerticesStart().View()[i] = rings.faces_[i];
        out->FacesVerticesCount().View()[i] = rings.faces_[i + 1] - rings.faces_[i];
    }
    return out->IsManifoldSurface() ? out : nullptr;
}
}
