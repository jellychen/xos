/**
 * @file m.h
 * @brief Window-local selection over a process-lifetime system font snapshot.
 */
#ifndef APP_SR3D_COMPONENTS_ACT_FONT_M_H
#define APP_SR3D_COMPONENTS_ACT_FONT_M_H

#include "family.h"

namespace XOS::Sr3d::Detail {

class FontModel {
public:

    /** @brief Use the same localized family spelling in the picker and inspector. */
    static std::string Caption(const SystemFonts::Font& face, std::string_view locale);

    /** @brief Build search keys on a worker. The catalog must outlive the model. */
    void Build(std::span<const SystemFonts::Font> catalog, std::string_view locale, int initial);
    /** @brief Filter family and face names, retaining selection when possible. */
    void Search(std::string_view query);
    void Select(std::size_t row, std::size_t style);

    [[nodiscard]] std::size_t Count() const {
        return rows_.size();
    }

    [[nodiscard]] std::size_t Row() const {
        return row_;
    }

    [[nodiscard]] std::size_t Style() const {
        return style_;
    }

    [[nodiscard]] const FontFamily& At(std::size_t i) const {
        return families_[rows_[i]];
    }

    [[nodiscard]] Face AtFace(std::size_t i) const;

    [[nodiscard]] Face Selected() const {
        return Count() ? AtFace(row_) : nullptr;
    }

    [[nodiscard]] int Result() const;

private:

    std::span<const SystemFonts::Font> catalog_;
    std::vector<FontFamily>            families_;
    std::vector<std::size_t>           rows_;
    Face                               last_selection_ = nullptr;
    std::size_t                        row_            = 0;
    std::size_t                        style_          = 0;
};

}

#endif
