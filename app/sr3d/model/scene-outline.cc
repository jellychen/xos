/**
 * @file scene-outline.cc
 * @brief Atomic hierarchy operations with no rendering or UI dependencies.
 */
#include "scene-outline.h"
#include <algorithm>
#include <atomic>
#include <unordered_set>

namespace XOS::Sr3d::Detail {
SceneId SceneOutline::NewId() {
    static std::atomic<SceneId> next{1};
    return next.fetch_add(1, std::memory_order_relaxed);
}

SceneOutline SceneOutline::Flat(int objects, int lights) {
    SceneOutline tree;
    for (int i = lights - 1; i >= 0; --i) {
        tree.rows_.push_back({NewId(), SceneKind::LIGHT, i});
    }
    for (int i = objects - 1; i >= 0; --i) {
        tree.rows_.push_back({NewId(), SceneKind::OBJECT, i});
    }
    return tree;
}

bool SceneOutline::Valid(int objects, int lights) const {
    if (objects < 0 || lights < 0 || std::size_t(objects) + lights > rows_.size()) {
        return false;
    }
    std::unordered_set<SceneId> ids;
    ids.reserve(rows_.size());
    std::vector<bool> meshes(objects), lamps(lights);
    int               maximum = 0, folders = 0;
    for (const auto& row : rows_) {
        if (!row.id_ || !ids.insert(row.id_).second || row.depth_ < 0 || row.depth_ > kMaxDepth ||
            row.depth_ > maximum || row.alias_.size() > 4096 ||
            row.alias_.find_first_of("\r\n") != std::string::npos ||
            row.alias_.find('\0') != std::string::npos) {
            return false;
        }
        maximum = row.depth_ + (row.kind_ == SceneKind::FOLDER);
        if (row.kind_ == SceneKind::FOLDER) {
            if (++folders > kMaxFolders || row.index_ != -1 || row.alias_.empty()) {
                return false;
            }
            continue;
        }
        if (row.kind_ != SceneKind::OBJECT && row.kind_ != SceneKind::LIGHT) {
            return false;
        }
        auto& seen = row.kind_ == SceneKind::OBJECT ? meshes : lamps;
        if (row.index_ < 0 || row.index_ >= int(seen.size()) || seen[row.index_]) {
            return false;
        }
        seen[row.index_] = true;
    }
    return int(rows_.size()) == objects + lights + folders;
}

int SceneOutline::Find(SceneId id) const {
    const auto it = std::ranges::find(rows_, id, &SceneEntry::id_);
    return it == rows_.end() ? -1 : int(it.index_);
}

SceneId SceneOutline::Id(SceneKind kind, int index) const {
    for (const auto& row : rows_) {
        if (row.kind_ == kind && row.index_ == index) {
            return row.id_;
        }
    }
    return 0;
}

int SceneOutline::End(int first) const {
    int end = first + 1;
    while (end < int(rows_.size()) && rows_[end].depth_ > rows_[first].depth_) {
        ++end;
    }
    return end;
}

bool SceneOutline::Reveal(SceneId id) {
    int index = Find(id);
    if (index < 0) {
        return false;
    }
    int depth = std::as_const(rows_)[index].depth_;
    while (index > 0 && depth > 0) {
        const auto& parent = std::as_const(rows_)[--index];
        if (parent.depth_ < depth) {
            if (!parent.expanded_) {
                rows_[index].expanded_ = true;
            }
            depth = parent.depth_;
        }
    }
    return true;
}

SceneId SceneOutline::Insert(SceneKind kind, int index, SceneId parent, std::string name) {
    const int at = parent ? Find(parent) : -1;
    if (parent &&
        (at < 0 || rows_[at].kind_ != SceneKind::FOLDER || rows_[at].depth_ >= kMaxDepth)) {
        return 0;
    }
    if (kind == SceneKind::FOLDER &&
        (name.empty() || name.size() > 4096 || name.find_first_of("\r\n") != std::string::npos ||
         name.find('\0') != std::string::npos ||
         std::ranges::count(rows_, kind, &SceneEntry::kind_) >= kMaxFolders)) {
        return 0;
    }
    const auto id    = NewId();
    const int  depth = parent ? rows_[at].depth_ + 1 : 0;
    rows_.emplace_back();
    for (int i = int(rows_.size()) - 1; i > at + 1; --i) {
        rows_[i] = std::move(rows_[i - 1]);
    }
    rows_[at + 1] = SceneEntry{id, kind, index, depth, std::move(name)};
    if (parent) {
        Reveal(id);
    }
    return id;
}

std::set<SceneId> SceneOutline::Descendants(const std::set<SceneId>& ids) const {
    std::set<SceneId> result;
    for (int i = 0; i < int(rows_.size());) {
        if (!ids.contains(rows_[i].id_)) {
            ++i;
            continue;
        }
        const int end = End(i);
        while (i < end) {
            result.insert(rows_[i++].id_);
        }
    }
    return result;
}

bool SceneOutline::Move(const std::set<SceneId>& ids, SceneId target, SceneDrop where) {
    const int at = Find(target);
    if (ids.empty() || (target && at < 0) || (!target && where != SceneDrop::INSIDE) ||
        (at >= 0 && where == SceneDrop::INSIDE && rows_[at].kind_ != SceneKind::FOLDER)) {
        return false;
    }
    const int boundary = at < 0                       ? int(rows_.size())
                         : where == SceneDrop::BEFORE ? at
                         : where == SceneDrop::AFTER  ? End(at)
                                                      : at + 1;
    const int depth    = at < 0 ? 0 : rows_[at].depth_ + (where == SceneDrop::INSIDE);
    // Stage the permutation as small indices, avoiding a deep copy of unrelated names.
    const auto&      source = std::as_const(rows_);
    std::vector<int> order, moved;
    order.reserve(rows_.size());
    moved.reserve(ids.size());
    std::size_t      insert = 0, found = 0;
    std::vector<int> depths;
    for (int i = 0; i < int(source.size());) {
        if (!ids.contains(source[i].id_)) {
            insert += i < boundary;
            order.push_back(i++);
            continue;
        }
        const int end   = End(i);
        const int delta = depth - source[i].depth_;
        for (; i < end; ++i) {
            const auto& entry = source[i];
            if (entry.id_ == target || entry.depth_ + delta > kMaxDepth) {
                return false;
            }
            found += ids.contains(entry.id_);
            moved.push_back(i);
            depths.push_back(entry.depth_ + delta);
        }
    }
    if (found != ids.size()) {
        return false;
    }
    order.insert(order.begin() + insert, moved.begin(), moved.end());
    auto next = rows_;
    for (std::size_t i = 0; i < order.size(); ++i) {
        if (int(i) != order[i]) {
            next[i] = source[order[i]];
        }
    }
    for (std::size_t i = 0; i < moved.size(); ++i) {
        next[insert + i].depth_ = depths[i];
    }
    const auto lead = source[moved.front()].id_;
    rows_           = std::move(next);
    return Reveal(lead);
}

void SceneOutline::Erase(const std::set<SceneId>& ids) {
    if (ids.empty()) {
        return;
    }
    std::vector<int> objects(rows_.size() + 1), lights(rows_.size() + 1);
    for (const auto& row : rows_) {
        if (row.index_ >= 0 && ids.contains(row.id_)) {
            ++(row.kind_ == SceneKind::OBJECT ? objects : lights)[row.index_ + 1];
        }
    }
    for (std::size_t i = 1; i < objects.size(); ++i) {
        objects[i] += objects[i - 1];
        lights[i] += lights[i - 1];
    }
    std::size_t kept = 0;
    for (std::size_t i = 0; i < rows_.size(); ++i) {
        const auto& row = std::as_const(rows_)[i];
        if (ids.contains(row.id_)) {
            continue;
        }
        const int delta =
            row.index_ < 0 ? 0 : (row.kind_ == SceneKind::OBJECT ? objects : lights)[row.index_];
        if (kept != i) {
            rows_[kept] = std::move(rows_[i]);
        }
        if (delta) {
            rows_[kept].index_ -= delta;
        }
        ++kept;
    }
    rows_.resize(kept);
}

bool SceneOutline::SameContent(const SceneOutline& other) const {
    return rows_.size() == other.rows_.size() &&
           rows_.VisitChanges(other.rows_, [](auto, const auto& a, const auto& b) {
               return a.id_ == b.id_ && a.depth_ == b.depth_ && a.alias_ == b.alias_ &&
                      a.index_ == b.index_ && a.kind_ == b.kind_;
           });
}
}
