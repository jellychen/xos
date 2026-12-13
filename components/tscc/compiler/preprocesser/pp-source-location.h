/**
 * @file pp-source-location.h
 * @brief Records a logical filename or source index, line and column.
 */

#ifndef TSCC_PP_SOURCE_LOCATION_H
#define TSCC_PP_SOURCE_LOCATION_H

#include "pp-strings.h"

#include "pp-common.h"

namespace XOS::TSCC::PP {

/**
 * @brief Records a logical filename or source index, line and column.
 */
struct TSourceLoc {
    /**
     * @brief Resets a source location and optionally assigns its source-string number.
     */
    void Init() {
        name_   = nullptr;
        string_ = 0;
        line_   = 0;
        column_ = 0;
    }

    /**
     * @brief Resets a source location and optionally assigns its source-string number.
     *
     * @param stringNum Logical source-string identifier stored when initializing the location.
     */
    void Init(int stringNum) {
        Init();
        string_ = stringNum;
    }

    /**
     * @brief Returns the descriptive filename when present, otherwise the source-string number.
     *
     * @param quoteStringName Whether a descriptive filename should be enclosed in double quotes.
     * @return A new standard string containing the filename or decimal source number.
     */
    std::string GetStringNameOrNum(bool quoteStringName = true) const {
        if (name_ != nullptr) {
            TString     qstr = quoteStringName ? (Text::kQuote + *name_ + Text::kQuote) : *name_;
            std::string ret_str(qstr.c_str());
            return ret_str;
        }
        return std::to_string((long long)string_);
    }

    /**
     * @brief Returns the optional descriptive filename without allocating a new string.
     *
     * @return Borrowed NUL-terminated filename, or null when only a source number is available.
     */
    const char* GetFilename() const {
        if (name_ == nullptr) {
            return nullptr;
        }
        return name_->c_str();
    }

    /**
     * @brief Returns the descriptive filename or an empty string when no name is stored.
     *
     * @return Borrowed filename text, or a static empty string when no name is available.
     */
    const char* GetFilenameStr() const {
        return name_ == nullptr ? Text::kEmpty : name_->c_str();
    }

    /**
     * @brief Optional pooled filename; null means that string_ identifies the source.
     */
    TString* name_;

    /**
     * @brief Logical source-string identifier; negative values are reserved for internal preambles.
     */
    int string_;

    /**
     * @brief Logical source line number; user line directives may select zero.
     */
    int64_t line_;

    /**
     * @brief Logical source column number tracked by the scanner.
     */
    int column_;
};

}  // namespace XOS::TSCC::PP

#endif
