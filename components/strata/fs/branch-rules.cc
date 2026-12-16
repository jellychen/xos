/**
 * @file branch-rules.cc
 * @brief Bounded inclusion and iterative path matching for last-writer merge rules.
 */

#include "branch-rules.h"

#include "branch-text.h"
#include "history.h"
#include "links.h"

#include <algorithm>
#include <map>

namespace XOS::Strata::Detail {

namespace {

using RuleFiles = std::map<std::string, std::string, std::less<>>;

constexpr View kSpace = " \n\t\r\f\v";

/**
 * @brief Ignore surrounding ASCII whitespace without changing the pattern body.
 * @param value Rule line or include argument.
 * @return Trimmed view.
 */
View Trim(View value) {
    const auto start = value.find_first_not_of(kSpace);
    if (start == View::npos) {
        return {};
    }
    return value.substr(start, value.find_last_not_of(kSpace) - start + 1);
}

/**
 * @brief Recognize a single file name in a root-relative include directive.
 * @param line Trimmed line from a rules file.
 * @return Absolute name, or empty for an ordinary rule.
 */
std::string Include(View line) {
    constexpr View prefix = "%include";
    if (!line.starts_with(prefix) || line.size() == prefix.size() ||
        kSpace.find(line[prefix.size()]) == View::npos) {
        return {};
    }
    const auto name  = Trim(line.substr(prefix.size()));
    const auto start = name.find_first_not_of('/');
    if (start == View::npos || name.find_first_of(kSpace) != View::npos) {
        return {};
    }
    return "/" + std::string(name.substr(start));
}

/**
 * @brief Visit includes in file order. A previously visited file consumes no extra budget.
 * @param engine Locked reader.
 * @param revision Fixed destination snapshot.
 * @param name Absolute rules filename.
 * @param files Discovered file contents, including misses and binary files.
 */
void Discover(Engine& engine, Number revision, const std::string& name, RuleFiles& files) {
    if (files.size() >= 16 || engine.db_.error_ || name.size() > 4096) {
        return;
    }
    auto [entry, added] = files.try_emplace(name);
    if (!added) {
        return;
    }
    auto& contents = entry->second;
    if (!ReadMergeText(engine, name, Find(engine, name, revision), contents)) {
        contents.clear();
        return;
    }
    View pending = contents;
    while (!pending.empty() && files.size() < 16) {
        const auto end     = pending.find('\n');
        const auto include = Include(Trim(pending.substr(0, end)));
        if (!include.empty()) {
            Discover(engine, revision, include, files);
        }
        if (end == View::npos) {
            break;
        }
        pending.remove_prefix(end + 1);
    }
}

/**
 * @brief Expand only the last occurrence of each rule source to bound cycles and repetition.
 * @param files Admitted files consumed one time each.
 * @param name Rules filename.
 * @param rules Destination in descending priority.
 */
void Expand(RuleFiles& files, const std::string& name, std::vector<std::string>& rules) {
    auto entry = files.extract(name);
    if (!entry) {
        return;
    }
    View pending = entry.mapped();
    while (!pending.empty()) {
        const auto split = pending.rfind('\n');
        const auto line  = Trim(pending.substr(split == View::npos ? 0 : split + 1));
        pending          = split == View::npos ? View{} : pending.substr(0, split);
        if (line.empty() || line.front() == '#') {
            continue;
        }
        const auto include = Include(line);
        if (include.empty()) {
            rules.emplace_back(line);
        } else {
            Expand(files, include, rules);
        }
    }
}

/**
 * @brief Match wildcard tokens by propagating reachable positions in the path.
 * @param pattern Rule without negation or unneeded separators.
 * @param path Path without the leading slash.
 * @param current Reusable input states.
 * @param next Reusable output states.
 * @return True if the pattern ends at a matching component boundary.
 */
bool MatchesPath(
    View                        pattern,
    View                        path,
    std::vector<unsigned char>& current,
    std::vector<unsigned char>& next) {
    if (pattern.ends_with('/')) {
        pattern.remove_suffix(1);
    }
    const bool anchored = pattern.find('/') != View::npos;
    if (pattern.starts_with('/')) {
        pattern.remove_prefix(1);
    }
    if (pattern.empty()) {
        return false;
    }
    current.assign(path.size() + 1, 0);
    current[0] = 1;
    if (!anchored) {
        for (std::size_t i = 0; i < path.size(); ++i) {
            current[i + 1] = path[i] == '/';
        }
    }
    for (std::size_t k = 0; k < pattern.size(); ++k) {
        const char token = pattern[k];
        const bool glob  = token == '*' && pattern.substr(k).starts_with("**");
        const bool directories =
            glob && (!k || pattern[k - 1] == '/') && pattern.substr(k).starts_with("**/");
        next.assign(path.size() + 1, 0);
        bool reached = false;
        for (std::size_t i = 0; i <= path.size(); ++i) {
            if (token == '*') {
                reached = reached || current[i];
                next[i] = current[i] || (reached && (!directories || (i && path[i - 1] == '/')));
                if (!glob && i < path.size() && path[i] == '/') {
                    reached = false;
                }
            } else if (current[i] && i < path.size()) {
                if (token == '?' && path[i] != '/') {
                    auto end = i + 1;
                    while (end < path.size() && (path[end] & 0xc0) == 0x80) {
                        ++end;
                    }
                    next[end] = 1;
                } else if (token != '?' && token == path[i]) {
                    next[i + 1] = 1;
                }
            }
        }
        k += directories ? 2 : glob ? 1 : 0;
        current.swap(next);
        if (std::ranges::find(current, 1) == current.end()) {
            return false;
        }
    }
    for (auto slash = path.find('/'); slash != View::npos; slash = path.find('/', slash + 1)) {
        if (current[slash]) {
            return true;
        }
    }
    return current.back() != 0;
}

}

/**
 * @brief Resolve rules from the destination tree without consulting the live working copy.
 * @param engine Locked reader.
 * @param revision Retained destination revision.
 * @param rules Highest priority first.
 */
void LoadMergeRules(Engine& engine, Number revision, std::vector<std::string>& rules) {
    RuleFiles files;
    Discover(engine, revision, "/.lww", files);
    Expand(files, "/.lww", rules);
}

/**
 * @brief The highest-priority matching rule determines whether a time-based decision applies.
 * @param rules Rules in priority order.
 * @param path Absolute file name.
 * @return True for a positive match.
 */
bool LastWriter(const std::vector<std::string>& rules, View path) {
    std::vector<unsigned char> current, next;
    for (View rule : rules) {
        const bool negative = rule.starts_with('!');
        if (MatchesPath(rule.substr(negative ? 1 : 0), path.substr(1), current, next)) {
            return !negative;
        }
    }
    return false;
}

/**
 * @brief Select a surviving parent timestamp when an entry was deleted.
 * @param engine Locked reader.
 * @param path Entry path.
 * @param revision Snapshot id.
 * @return Visible timestamp or zero on failure.
 */
Number MergeTime(Engine& engine, const std::string& path, Number revision) {
    auto entry = Find(engine, path, revision);
    if (entry.mode_ || path == "/") {
        return entry.time_;
    }
    auto parent = Parent(path);
    while (!engine.db_.error_) {
        entry = Find(engine, parent, revision);
        if (entry.mode_ || parent == "/") {
            return entry.time_;
        }
        parent = Parent(parent);
    }
    return 0;
}

}
