/**
 * @file m.cc
 * @brief Index and project localized family names without loading outlines.
 */
#include "m.h"
#include <algorithm>
#include <map>

namespace XOS::Sr3d::Detail {
namespace {

std::string Fold(std::string_view text) {
    std::string result;
    result.reserve(text.size());
    for (char c : text) {
        if (c == ' ' || c == '-' || c == '_' || c == '\t') {
            continue;
        }
        result.push_back(c >= 'A' && c <= 'Z' ? char(c + 'a' - 'A') : c);
    }
    return result;
}

int Rank(Face face) {
    const auto style = Fold(face->style_);
    if (style.empty() || style == "regular" || style == "normal" || style == "roman" ||
        style == "book") {
        return 0;
    }
    if (style.find("italic") != std::string::npos || style.find("oblique") != std::string::npos) {
        return 4;
    }
    if (style == "medium" || style == "light") {
        return 1;
    }
    return style == "bold" ? 2 : 3;
}

unsigned Language(std::string_view tag) {
    if (tag == "zh-Hant") {
        return 0x404;
    }
    if (tag.starts_with("zh")) {
        return 0x804;
    }
    if (tag == "ja") {
        return 0x411;
    }
    if (tag == "ko") {
        return 0x412;
    }
    if (tag == "de") {
        return 0x407;
    }
    if (tag == "fr") {
        return 0x40c;
    }
    if (tag == "it") {
        return 0x410;
    }
    if (tag == "es") {
        return 0xc0a;
    }
    return 0x409;
}

}

std::string FontModel::Caption(const SystemFonts::Font& face, std::string_view locale) {
    std::string name     = face.family_;
    const auto  language = Language(locale);
    for (const auto& [id, alias] : face.family_names_) {
        if (id == language && !alias.empty()) {
            name = alias;
            break;
        }
    }
    if (name.empty()) {
        return face.full_name_;
    }
    if (!face.style_.empty()) {
        name += "  ·  " + face.style_;
    }
    return name;
}

void FontModel::Build(
    std::span<const SystemFonts::Font> catalog,
    std::string_view                   locale,
    int                                initial) {
    *this                                             = {};
    catalog_                                          = catalog;
    const auto                               language = Language(locale);
    std::map<std::string, std::vector<Face>> groups;
    for (const auto& face : catalog) {
        if (face.family_.empty() || face.family_.front() == '.') {
            continue;
        }
        auto& group = groups[face.family_];
        if (std::none_of(group.begin(), group.end(), [&](Face other) {
                if (!face.postscript_name_.empty()) {
                    return face.postscript_name_ == other->postscript_name_;
                }
                return face.style_ == other->style_ && face.full_name_ == other->full_name_;
            })) {
            group.push_back(&face);
        }
    }
    for (auto& [name, group] : groups) {
        std::stable_sort(
            group.begin(), group.end(), [](Face a, Face b) { return Rank(a) < Rank(b); });
        auto& family  = families_.emplace_back();
        family.name_  = name;
        family.key_   = Fold(name);
        family.faces_ = std::move(group);
        for (auto face : family.faces_) {
            for (const auto& [id, alias] : face->family_names_) {
                if (id == language && family.name_ == name) {
                    family.name_ = alias;
                }
                if (family.key_.find(Fold(alias)) == std::string::npos) {
                    family.key_ += "|" + Fold(alias);
                }
            }
            family.keys_.push_back(
                Fold(face->full_name_) + "|" + Fold(face->postscript_name_) + "|" +
                Fold(face->style_));
        }
    }
    std::sort(families_.begin(), families_.end(), [](const auto& a, const auto& b) {
        return Fold(a.faces_.front()->family_) < Fold(b.faces_.front()->family_);
    });
    Search({});
    if (initial < 0 || static_cast<std::size_t>(initial) >= catalog.size()) {
        return;
    }
    for (std::size_t i = 0; i < Count(); ++i) {
        const auto& faces = At(i).faces_;
        auto        it    = std::find(faces.begin(), faces.end(), &catalog[initial]);
        if (it != faces.end()) {
            Select(i, it - faces.begin());
            break;
        }
    }
}

void FontModel::Search(std::string_view query) {
    if (Selected()) {
        last_selection_ = Selected();
    }
    const auto term = Fold(query);
    rows_.clear();
    row_ = style_ = 0;
    int best      = -1;
    for (std::size_t i = 0; i < families_.size(); ++i) {
        auto& family     = families_[i];
        family.match_    = 0;
        const bool named = family.key_.find(term) != std::string::npos;
        int        score = named ? 0 : -1;
        if (!term.empty()) {
            if (named && (Fold(family.name_) == term || Fold(family.faces_[0]->family_) == term)) {
                score = 3;
            }
            for (std::size_t j = 0; j < family.keys_.size(); ++j) {
                if (family.keys_[j].find(term) == std::string::npos) {
                    continue;
                }
                const auto face = family.faces_[j];
                const int  rank =
                    (Fold(face->postscript_name_) == term || Fold(face->full_name_) == term)
                         ? 2
                         : (named ? 0 : 1);
                if (rank > score) {
                    score         = rank;
                    family.match_ = j;
                }
            }
        }
        if (score < 0) {
            continue;
        }
        if (term.empty() && last_selection_) {
            auto it = std::find(family.faces_.begin(), family.faces_.end(), last_selection_);
            if (it != family.faces_.end()) {
                row_   = rows_.size();
                style_ = it - family.faces_.begin();
            }
        } else if (score > best) {
            best   = score;
            row_   = rows_.size();
            style_ = family.match_;
        }
        rows_.push_back(i);
    }
}

void FontModel::Select(std::size_t row, std::size_t style) {
    if (row >= Count() || style >= At(row).faces_.size()) {
        return;
    }
    row_   = row;
    style_ = style;
}

Face FontModel::AtFace(std::size_t i) const {
    const auto& family = At(i);
    return family.faces_[i == row_ ? style_ : family.match_];
}

int FontModel::Result() const {
    return Selected() ? static_cast<int>(Selected() - catalog_.data()) : -1;
}

}
