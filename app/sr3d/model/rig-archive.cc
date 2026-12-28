/**
 * @file rig-archive.cc
 * @brief Store scalar channels without serializing library handles, padding or undo data.
 */
#include "rig-archive.h"
#include "world-geometry.h"
#include "soup/soup.h"
#include <cmath>
#include <cstring>
#include <stdexcept>

namespace XOS::Sr3d::Detail {
namespace {
namespace R = TS::Rig;

void Check(bool ok) {
    if (!ok) {
        throw std::invalid_argument("Invalid armature");
    }
}

void Accept(R::Result r) {
    Check(bool(r));
}

struct Writer {
    std::string bytes;

    void Count(uint32_t n) {
        bytes.append(reinterpret_cast<const char*>(&n), sizeof n);
    }

    void Scalar(double x) {
        bytes.append(reinterpret_cast<const char*>(&x), sizeof x);
    }

    void Vec(glm::dvec3 v) {
        Scalar(v.x);
        Scalar(v.y);
        Scalar(v.z);
    }

    void Pose(const R::Pose& p) {
        Vec(p.translation_);
        Vec(p.rotation_);
        Vec(p.scale_);
        Count(uint32_t(p.interpolation_));
        Count(p.quaternion_.has_value());
        if (p.quaternion_) {
            const auto q = *p.quaternion_;
            Scalar(q.w);
            Vec({q.x, q.y, q.z});
        }
    }

    void Curves(const R::Pose& p) {
        Count(bool(p.curves_));
        if (!p.curves_) {
            return;
        }
        for (auto& shape : *p.curves_) {
            Count(shape.keyed_ | (shape.bezier_ << 1));
            if (shape.bezier_) {
                for (auto h : {shape.in_, shape.out_}) {
                    Scalar(h.x);
                    Scalar(h.y);
                }
            }
        }
    }

    void Goal(const R::IKTarget& g) {
        Vec(g.position_);
        Count(uint32_t(g.interpolation_));
        Scalar(g.influence_);
        Scalar(g.roll_.x);
        Scalar(g.roll_.y);
        Count(g.pole_.has_value());
        if (g.pole_) {
            Vec(*g.pole_);
        }
    }
};

struct Reader {
    std::string_view data;

    template <class T>
    T Read() {
        Check(data.size() >= sizeof(T));
        T v;
        std::memcpy(&v, data.data(), sizeof(T));
        data.remove_prefix(sizeof(T));
        return v;
    }

    uint32_t Count(uint32_t limit = UINT32_MAX) {
        auto n = Read<uint32_t>();
        Check(n <= limit);
        return n;
    }

    double Scalar() {
        auto x = Read<double>();
        Check(std::isfinite(x));
        return x;
    }

    glm::dvec3 Vec() {
        return {Scalar(), Scalar(), Scalar()};
    }

    R::Pose Pose() {
        R::Pose p;
        p.translation_   = Vec();
        p.rotation_      = Vec();
        p.scale_         = Vec();
        p.interpolation_ = R::Interpolation(Count(2));
        if (Count(1)) {
            auto w        = Scalar();
            p.quaternion_ = glm::dquat(w, Vec());
        }
        return p;
    }

    void Curves(R::Pose& p) {
        if (!Count(1)) {
            return;
        }
        auto shapes = std::make_shared<R::Pose::Curves>();
        for (auto& shape : *shapes) {
            auto flags    = Count(3);
            shape.keyed_  = flags & 1;
            shape.bezier_ = flags & 2;
            if (shape.bezier_) {
                shape.in_  = {Scalar(), Scalar()};
                shape.out_ = {Scalar(), Scalar()};
                Check(
                    shape.in_.x >= 0 && shape.in_.x <= 1 && shape.out_.x >= 0 && shape.out_.x <= 1);
            }
        }
        p.curves_ = shapes;
    }

    R::IKTarget Goal() {
        R::IKTarget g;
        g.position_      = Vec();
        g.interpolation_ = R::Interpolation(Count(2));
        g.influence_     = Scalar();
        g.roll_          = {Scalar(), Scalar()};
        if (Count(1)) {
            g.pole_ = Vec();
        }
        return g;
    }
};
}

// Format 7 wraps a complete v6 payload for one object. Keep offsets outside
// the payload so assembly only needs one decode and one binding operation.
std::optional<RigMember> RigMembership(std::string_view bytes) {
    try {
        Reader r{bytes};
        if (r.Count() != 7) {
            return {};
        }
        RigMember a;
        a.group_ = r.Read<uint64_t>();
        a.count_ = r.Count(4096);
        Check(a.group_ && a.count_ > 1);
        a.ordinal_ = r.Count(a.count_ - 1);
        for (int i = 0; i < 4; ++i) {
            for (int j = 0; j < 4; ++j) {
                a.to_local_[i][j] = float(r.Scalar());
                Check(std::isfinite(a.to_local_[i][j]));
            }
        }
        Check(glm::determinant(a.to_local_) > 0 && std::isfinite(glm::determinant(a.to_local_)));
        for (int i = 0; i < 4; ++i) {
            Check(a.to_local_[i][3] == (i == 3 ? 1.f : 0.f));
        }
        auto h = r.Count(), n = r.Count();
        Check(h >= 4 && h <= r.data.size());
        a.header_ = r.data.substr(0, h);
        Check(Reader{a.header_}.Count() == 6);
        r.data.remove_prefix(h);
        a.vertices_ = r.Count();
        Check(a.vertices_ && n <= r.data.size() && a.vertices_ <= n / 40);
        a.rows_   = r.data.substr(0, n);
        a.tracks_ = r.data.substr(n);
        Check(!a.tracks_.empty());
        return a;
    } catch (const std::invalid_argument&) {
        return {};
    }
}

std::shared_ptr<const std::string> JoinRig(std::span<const RigMember> members) {
    if (members.empty() || members.front().count_ != members.size()) {
        return {};
    }
    const auto& first    = members.front();
    uint64_t    vertices = 0;
    for (size_t i = 0; i < members.size(); ++i) {
        const auto& a = members[i];
        if (a.ordinal_ != i || a.count_ != members.size() || a.group_ != first.group_ ||
            a.header_ != first.header_ || a.tracks_ != first.tracks_) {
            return {};
        }
        vertices += a.vertices_;
    }
    if (vertices > UINT32_MAX) {
        return {};
    }
    Writer w;
    w.bytes = first.header_;
    w.Count(uint32_t(vertices));
    for (const auto& a : members) {
        w.bytes += a.rows_;
    }
    w.bytes += first.tracks_;
    return std::make_shared<const std::string>(std::move(w.bytes));
}

std::shared_ptr<const std::string> SplitRig(
    std::string_view bytes,
    const RigRanges& ranges,
    uint64_t         group,
    size_t           ordinal,
    const glm::mat4& toLocal) {
    auto& offsets = ranges.offsets_;
    auto& ends    = ranges.ends_;
    if (ordinal >= ends.size() || offsets.size() != ends.size() + 1 || offsets.front() < 4 ||
        offsets.back() > bytes.size() || bytes.size() > UINT32_MAX) {
        return {};
    }
    const size_t header = offsets.front() - 4, n = offsets[ordinal + 1] - offsets[ordinal];
    Writer       w;
    w.Count(7);
    w.bytes.append(reinterpret_cast<const char*>(&group), sizeof group);
    w.Count(ends.size());
    w.Count(ordinal);
    for (int i = 0; i < 4; ++i) {
        for (int j = 0; j < 4; ++j) {
            w.Scalar(toLocal[i][j]);
        }
    }
    w.Count(header);
    w.Count(n);
    w.bytes += bytes.substr(0, header);
    w.Count(ends[ordinal] - (ordinal ? ends[ordinal - 1] : 0));
    w.bytes += bytes.substr(offsets[ordinal], n);
    w.bytes += bytes.substr(offsets.back());
    if (!RigMembership(w.bytes)) {
        return {};
    }
    return std::make_shared<const std::string>(std::move(w.bytes));
}

std::shared_ptr<const std::string>
EncodeRig(const R::Session& s, const RigClips& clips, RigRanges* ranges) {
    Writer w;
    w.Count(6);
    w.Count(clips.items_.size());
    w.Count(clips.active_);
    for (const auto& item : clips.items_) {
        w.Count(item.name_.size());
        w.bytes += item.name_;
        w.Count(item.end_);
        w.Count(item.fps_);
        w.Count(item.interpolation_);
        w.Count(item.loop_);
        w.Count(uint32_t(item.data_->frame_));
        w.Count(item.strips_.size());
        for (auto& strip : item.strips_) {
            w.Count(strip.source_);
            w.Count(strip.start_);
            w.Count(strip.length_);
            w.Count(strip.muted_);
            w.Count(
                strip.reverse_ | (strip.additive_ << 1) | (strip.auto_blend_ << 2) |
                (strip.solo_ << 3));
            w.Count(strip.influence_);
            w.Count(strip.repeat_);
            w.Count(strip.fade_in_);
            w.Count(strip.fade_out_);
        }
    }
    w.Count(uint32_t(s.GetSkinning()));
    auto bones = s.Bones();
    w.Count(bones.size());
    for (size_t i = 0; i < bones.size(); ++i) {
        auto& b = bones[i];
        w.Count(b.name_.size());
        w.bytes += b.name_;
        w.Vec(b.head_);
        w.Vec(b.tail_);
        w.Count(b.parent_);
        w.Scalar(b.roll_);
        w.Count(b.keep_offset_);
        auto c = i < clips.controls_.size() ? clips.controls_[i] : Nerion::BoneControl::Style{};
        w.Count(uint32_t(c.form_));
        w.Count(c.tint_);
        w.Count(c.group_);
        w.Count(c.size_);
        w.Count(c.shift_ + 100);
    }
    auto points = s.Rest()->Vertices().View();
    w.Count(points.size());
    if (ranges) {
        ranges->offsets_ = {w.bytes.size()};
    }
    for (uint32_t i = 0; i < points.size(); ++i) {
        w.Vec(points[i]);
        auto row = s.GetWeights(i);
        w.Count(row.size());
        for (auto inf : row) {
            w.Count(inf.bone_);
            w.Scalar(inf.weight_);
        }
        if (ranges && ranges->offsets_.size() <= ranges->ends_.size() &&
            ranges->ends_[ranges->offsets_.size() - 1] == i + 1) {
            ranges->offsets_.push_back(w.bytes.size());
        }
    }
    for (uint32_t i = 0; i < bones.size(); ++i) {
        w.Count(s.IsLocked(i));
    }
    for (const auto& item : clips.items_) {
        const auto& clip = *item.data_;
        for (uint32_t i = 0; i < bones.size(); ++i) {
            w.Pose(clip.pose_[i]);
            const auto& keys = *clip.keys_[i];
            w.Count(keys.size());
            for (auto& [frame, p] : keys) {
                w.Count(uint32_t(frame));
                w.Pose(p);
                w.Curves(p);
            }
            auto link = clip.follows_.find(i);
            w.Count(link != clip.follows_.end());
            if (link != clip.follows_.end()) {
                const auto& f = link->second;
                w.Count(f.target_);
                w.Count(uint32_t(f.mode_));
                w.Scalar(f.influence_);
                w.Vec(f.offset_);
                w.Scalar(f.rotation_.w);
                w.Vec({f.rotation_.x, f.rotation_.y, f.rotation_.z});
                w.Count(f.keys_->size());
                for (auto& [at, key] : *f.keys_) {
                    w.Count(uint32_t(at));
                    w.Scalar(key.value_);
                    w.Count(uint32_t(key.interpolation_));
                }
            }
            auto found = clip.goals_.find(i);
            w.Count(found != clip.goals_.end());
            if (found != clip.goals_.end()) {
                const auto& g = found->second;
                w.Count(g.constraint_.enabled_);
                w.Count(g.constraint_.root_);
                w.Goal(g.constraint_.target_);
                w.Goal(g.control_);
                w.Count(g.keys_->size());
                for (auto& [frame, value] : *g.keys_) {
                    w.Count(uint32_t(frame));
                    w.Goal(value);
                }
            }
        }
    }
    return std::make_shared<const std::string>(std::move(w.bytes));
}

bool DecodeRig(
    std::string_view        bytes,
    Cage&                   cage,
    R::Session&             s,
    RigClips&               clips,
    std::span<const size_t> ends) {
    try {
        auto member = RigMembership(bytes);
        if (member) {
            bytes = bytes.substr(size_t(member->header_.data() - bytes.data()));
        }
        Reader     r{bytes};
        const auto format = r.Count(6);
        Check(format >= 1);
        const auto actions = format == 1 ? 1u : r.Count();
        Check(actions && actions <= r.data.size() / 100);
        RigClips loaded;
        loaded.active_ = format == 1 ? 0 : int(r.Count(actions - 1));
        loaded.items_.resize(actions);
        std::vector<int> frames(actions);
        for (size_t j = 0; j < actions; ++j) {
            auto& item = loaded.items_[j];
            if (format >= 2) {
                auto length = r.Count(256);
                Check(length && length <= r.data.size());
                item.name_ = r.data.substr(0, length);
                r.data.remove_prefix(length);
            }
            item.end_ = r.Count(10000);
            item.fps_ = r.Count(120);
            Check(item.end_ && item.fps_);
            if (format >= 2) {
                item.interpolation_ = r.Count(2);
                item.loop_          = r.Count(1);
            }
            frames[j] = int(r.Count(item.end_));
            if (format >= 4) {
                for (auto n = r.Count(10000); n; --n) {
                    RigStrip strip;
                    strip.source_ = r.Count(actions - 1);
                    strip.start_  = r.Count(10000);
                    strip.length_ = r.Count(10000);
                    strip.muted_  = r.Count(1);
                    Check(strip.length_ > 0 && strip.End() <= item.end_);
                    if (format >= 5) {
                        auto flags        = r.Count(15);
                        strip.reverse_    = flags & 1;
                        strip.additive_   = flags & 2;
                        strip.auto_blend_ = flags & 4;
                        strip.solo_       = flags & 8;
                        strip.influence_  = r.Count(100);
                        strip.repeat_     = r.Count(100);
                        strip.fade_in_    = r.Count(strip.length_);
                        strip.fade_out_   = r.Count(strip.length_);
                        Check(
                            strip.repeat_ > 0 && strip.fade_in_ + strip.fade_out_ <= strip.length_);
                        if (strip.solo_) {
                            Check(!strip.muted_ && std::ranges::none_of(item.strips_, [](auto& x) {
                                return x.solo_;
                            }));
                        }
                    }
                    item.strips_.push_back(strip);
                }
            }
        }
        for (auto& item : loaded.items_) {
            for (auto& strip : item.strips_) {
                Check(loaded.items_[strip.source_].strips_.empty());
            }
        }
        auto dual = r.Count(1), n = r.Count(512);
        Check(n > 0);
        std::vector<R::Bone> bones(n);
        for (uint32_t i = 0; i < n; ++i) {
            auto& b      = bones[i];
            auto  length = r.Count(256);
            Check(length && r.data.size() >= length);
            b.name_ = r.data.substr(0, length);
            r.data.remove_prefix(length);
            b.head_   = r.Vec();
            b.tail_   = r.Vec();
            b.parent_ = r.Count();
            Check(b.parent_ == R::kNoBone || b.parent_ < i);
            b.roll_ = r.Scalar();
            if (format >= 3) {
                b.keep_offset_ = r.Count(1);
            }
            if (format >= 6) {
                auto& c  = loaded.controls_.emplace_back();
                c.form_  = Nerion::BoneControl::Form(r.Count(7));
                c.tint_  = r.Count(5);
                c.group_ = r.Count(4);
                c.size_  = r.Count(200);
                Check(c.size_ >= 40);
                c.shift_ = int(r.Count(200)) - 100;
            }
        }
        if (member) {
            Check(bytes.size() - r.data.size() == member->header_.size());
        }
        auto count = r.Count();
        Check(count == cage.points_.size() && count <= r.data.size() / 40);
        std::vector<R::Weights> rows(count);
        for (uint32_t i = 0; i < count; ++i) {
            cage.points_[i] = r.Vec();
            auto size       = r.Count(n);
            Check(size > 0);
            for (uint32_t j = 0; j < size; ++j) {
                rows[i].push_back({r.Count(n - 1), r.Scalar()});
            }
        }
        if (member) {
            Check(r.data.size() == member->tracks_.size());
        }
        Accept(s.BindObjects(SoupFrom(cage), ends, bones, rows));
        Accept(s.BeginEdit());
        if (dual) {
            Accept(s.SetSkinning(R::Skinning::DUAL_QUATERNION));
        }
        if (format >= 2) {
            for (uint32_t i = 0; i < n; ++i) {
                if (r.Count(1)) {
                    Accept(s.Lock(i, true));
                }
            }
        }
        // Version one interleaves the shared lock flags with its only action.
        for (size_t j = 0; j < actions; ++j) {
            auto data    = std::make_shared<R::AnimationClip>();
            data->frame_ = frames[j];
            data->pose_.resize(n);
            data->keys_.resize(n);
            for (uint32_t i = 0; i < n; ++i) {
                if (format == 1 && r.Count(1)) {
                    Accept(s.Lock(i, true));
                }
                // Older drafts could key location on connected children. Resolve every
                // sample, including inactive clips, so seeking cannot split the joint.
                auto readPose = [&] {
                    auto p = r.Pose();
                    if (RigConnected(bones, i) && p.translation_ != glm::dvec3(0)) {
                        p.translation_      = {};
                        loaded.reconnected_ = true;
                    }
                    return p;
                };
                data->pose_[i] = readPose();
                auto keys      = std::make_shared<R::Track>();
                for (auto left = r.Count(10001); left; --left) {
                    auto at = r.Count(10000);
                    auto p  = readPose();
                    if (format >= 3) {
                        r.Curves(p);
                    }
                    Check(keys->emplace(at, p).second);
                }
                data->keys_[i] = std::move(keys);
                if (format >= 6 && r.Count(1)) {
                    auto& f       = data->follows_[i];
                    f.target_     = r.Count(n - 1);
                    f.mode_       = R::Follow::Mode(r.Count(2));
                    f.influence_  = r.Scalar();
                    f.offset_     = r.Vec();
                    const auto w  = r.Scalar();
                    f.rotation_   = glm::dquat(w, r.Vec());
                    auto strength = std::make_shared<R::Follow::Track>();
                    for (auto left = r.Count(10001); left; --left) {
                        auto           time = r.Count(10000);
                        R::Follow::Key key{r.Scalar(), R::Interpolation(r.Count(2))};
                        Check(strength->emplace(time, key).second);
                    }
                    f.keys_ = std::move(strength);
                }
                if (r.Count(1)) {
                    auto& g     = data->goals_[i];
                    auto& ik    = g.constraint_;
                    ik.enabled_ = r.Count(1);
                    ik.root_    = format >= 4 ? r.Count(i) : bones[i].parent_;
                    Check(ik.root_ < i);
                    for (auto joint = i; joint != ik.root_; joint = bones[joint].parent_) {
                        Check(RigConnected(bones, joint));
                    }
                    ik.clamp_  = true;
                    ik.target_ = r.Goal();
                    g.control_ = r.Goal();
                    auto track = std::make_shared<R::IKTrack>();
                    for (auto left = r.Count(10001); left; --left) {
                        auto at = r.Count(10000);
                        Check(track->emplace(at, r.Goal()).second);
                    }
                    g.keys_ = std::move(track);
                }
            }
            if (!data->follows_.empty() && int(j) != loaded.active_) {
                Accept(s.SetClip(*data));
            }
            loaded.items_[j].data_ = std::move(data);
        }
        Check(r.data.empty());
        Accept(s.SetClip(*loaded.items_[loaded.active_].data_));
        Accept(s.EndEdit());
        (void)s.RemoveOldestHistory(s.UndoCount());
        clips = std::move(loaded);
        return true;
    } catch (const std::exception&) {
        return false;
    }
}
}
