/**
 * @file strings.cc
 * @brief Strings for geometry primitives.
 */

#include "strings.h"

namespace XOS::TS::Base {

/**
 * @brief Removes leading and trailing whitespace in place.
 * @param str Text to process.
 */
void Strings::Trim(std::string& str) {
    RTrim(str);
    LTrim(str);
}

/**
 * @brief Removes trailing whitespace in place.
 * @param str Text to process.
 */
void Strings::RTrim(std::string& str) {
    str.erase(str.find_last_not_of(' ') + 1);
}

/**
 * @brief Removes leading whitespace in place.
 * @param str Text to process.
 */
void Strings::LTrim(std::string& str) {
    str.erase(0, str.find_first_not_of(' '));
}

/**
 * @brief Returns a copy without leading and trailing whitespace.
 * @param str Text to process.
 * @param output Destination for computed values.
 */
void Strings::TrimCopy(const std::string& str, std::string& output) {
    output = str;
    Trim(output);
}

/**
 * @brief Returns a copy without trailing whitespace.
 * @param str Text to process.
 * @param output Destination for computed values.
 */
void Strings::RTrimCopy(const std::string& str, std::string& output) {
    output = str;
    RTrim(output);
}

/**
 * @brief Returns a copy without leading whitespace.
 * @param str Text to process.
 * @param output Destination for computed values.
 */
void Strings::LTrimCopy(const std::string& str, std::string& output) {
    output = str;
    LTrim(output);
}

/**
 * @brief Converts the input to lower.
 * @param str Text to process.
 */
void Strings::ToLower(std::string& str) {
    std::transform(str.begin(), str.end(), str.begin(), ::tolower);
}

/**
 * @brief Converts the input to lower copy.
 * @param str Text to process.
 * @param ret Ret.
 */
void Strings::ToLowerCopy(const std::string& str, std::string& ret) {
    auto copy = str;
    ToLower(copy);
    ret = std::move(copy);
}

/**
 * @brief Converts the input to upper.
 * @param str Text to process.
 */
void Strings::ToUpper(std::string& str) {
    std::transform(str.begin(), str.end(), str.begin(), ::toupper);
}

/**
 * @brief Converts the input to upper copy.
 * @param str Text to process.
 * @param ret Ret.
 */
void Strings::ToUpperCopy(const std::string& str, std::string& ret) {
    auto copy = str;
    ToUpper(copy);
    ret = std::move(copy);
}

/**
 * @brief Tests equal for the supplied strings data.
 * @param l String used for this operation.
 * @param r Radius or right operand.
 * @return True if the supplied values satisfy the test.
 */
bool Strings::Equal(const std::string& l, const std::string& r) {
    return l == r;
}

/**
 * @brief Tests equal for the supplied strings data.
 * @param l String used for this operation.
 * @param r Radius or right operand.
 * @return True if the supplied values satisfy the test.
 */
bool Strings::Equal(const std::string& l, const char* r) {
    if (nullptr == r) {
        return false;
    }

    /*
     * Compare the length of l and r.
     */
    int lLen = l.length(), rLen = strlen(r);

    if (lLen != rLen) {
        return false;
    }

    /*
     * Compare the characters of l and r.
     */
    for (int i = 0; i < lLen; ++i) {
        if (l[i] != r[i]) {
            return false;
        }
    }

    return true;
}

/**
 * @brief Tests equal no case for the supplied strings data.
 * @param l String used for this operation.
 * @param r Radius or right operand.
 * @return True if the supplied values satisfy the test.
 */
bool Strings::EqualNoCase(const std::string& l, const std::string& r) {
    int lLen = l.length(), rLen = r.length();

    /*
     * Loop through l.
     */
    for (int i = 0; i < lLen; ++i) {
        /*
         * Get the character at index i.
         */
        auto firstValue  = l[i];
        auto secondValue = r[i];

        /*
         * Check if the characters are equal.
         */
        if (firstValue == secondValue) {
            continue;
        }

        if (std::islower(firstValue)) {
            firstValue -= 32;
        }
        if (std::islower(firstValue)) {
            secondValue -= 32;
        }

        if (firstValue != secondValue) {
            return false;
        }
    }

    return true;
}

/**
 * @brief Tests equal no case for the supplied strings data.
 * @param l String used for this operation.
 * @param r Radius or right operand.
 * @return True if the supplied values satisfy the test.
 */
bool Strings::EqualNoCase(const std::string& l, const char* r) {
    if (nullptr == r) {
        return false;
    }

    /*
     * L and r are both strings.
     */
    int lLen = l.length(), rLen = strlen(r);

    if (lLen != rLen) {
        return false;
    }

    for (int i = 0; i < lLen; ++i) {
        auto firstValue  = l[i];
        auto secondValue = r[i];

        if (firstValue == secondValue) {
            continue;
        }

        if (std::islower(firstValue)) {
            firstValue -= 32;
        }
        if (std::islower(firstValue)) {
            secondValue -= 32;
        }

        if (firstValue != secondValue) {
            return false;
        }
    }

    return true;
}

/**
 * @brief Checks whether the text begins with the supplied prefix.
 * @param str Text to process.
 * @param prefix Prefix.
 * @return True if the requested operation succeeds.
 */
bool Strings::StartWith(const std::string& str, const std::string& prefix) {
    return std::mismatch(prefix.begin(), prefix.end(), str.begin()).first == prefix.end();
}

/**
 * @brief Checks whether the text begins with the supplied prefix.
 * @param str Text to process.
 * @param prefix Prefix.
 * @return True if the requested operation succeeds.
 */
bool Strings::StartWith(const std::string& str, const char* prefix) {
    if (nullptr == prefix) {
        return false;
    }

    int strLen = str.length(), prefixLen = strlen(prefix);
    if (prefixLen > strLen) {
        return false;
    }

    for (int i = 0; i < prefixLen; ++i) {
        if (str[i] != prefix[i]) {
            return false;
        }
    }

    return true;
}

/**
 * @brief Computes the start with no case result for geometry.
 * @param str Text to process.
 * @param prefix Prefix.
 * @return True if the requested operation succeeds.
 */
bool Strings::StartWithNoCase(const std::string& str, const std::string& prefix) {
    int strLen = str.length(), prefixLen = prefix.length();

    if (prefixLen > strLen) {
        return false;
    }

    /*
     * Loop through each character of prefix.
     */
    for (int i = 0; i < prefixLen; ++i) {
        /*
         * Get current character of prefix.
         */
        auto firstValue  = str[i];
        auto secondValue = prefix[i];

        if (firstValue == secondValue) {
            continue;
        }

        if (std::islower(firstValue)) {
            firstValue -= 32;
        }

        if (std::islower(firstValue)) {
            secondValue -= 32;
        }

        if (firstValue != secondValue) {
            return false;
        }
    }

    return true;
}

/**
 * @brief Computes the start with no case result for geometry.
 * @param str Text to process.
 * @param prefix Prefix.
 * @return True if the requested operation succeeds.
 */
bool Strings::StartWithNoCase(const std::string& str, const char* prefix) {
    if (nullptr == prefix) {
        return false;
    }
    int strLen = str.length(), prefixLen = strlen(prefix);

    if (prefixLen > strLen) {
        return false;
    }

    for (int i = 0; i < prefixLen; ++i) {
        auto firstValue  = str[i];
        auto secondValue = prefix[i];

        if (firstValue == secondValue) {
            continue;
        }

        if (std::islower(firstValue)) {
            firstValue -= 32;
        }
        if (std::islower(firstValue)) {
            secondValue -= 32;
        }

        if (firstValue != secondValue) {
            return false;
        }
    }

    return true;
}

/**
 * @brief Checks whether the text begins with the supplied prefix.
 * @param str Text to process.
 * @param ch Char used for this operation.
 * @return True if the requested operation succeeds.
 */
bool Strings::StartWith(const std::string& str, const char ch) {
    return !str.empty() && str.front() == ch;
}

/**
 * @brief Checks whether the text ends with the supplied suffix.
 * @param str Text to process.
 * @param subffix Subffix.
 * @return True if the requested operation succeeds.
 */
bool Strings::EndWith(const std::string& str, const std::string& subffix) {
    return std::mismatch(subffix.rbegin(), subffix.rend(), str.rbegin()).first == subffix.rend();
}

/**
 * @brief Checks whether the text ends with the supplied suffix.
 * @param str Text to process.
 * @param subffix Subffix.
 * @return True if the requested operation succeeds.
 */
bool Strings::EndWith(const std::string& str, const char* subffix) {
    if (nullptr == subffix) {
        return false;
    }

    int strLen = str.length(), suffixLen = strlen(subffix);
    if (suffixLen > strLen) {
        return false;
    }

    for (int i = 0; i < suffixLen; ++i) {
        if (str[strLen - i - 1] != subffix[suffixLen - i - 1]) {
            return false;
        }
    }

    return true;
}

/**
 * @brief Computes the end with no case result for geometry.
 * @param str Text to process.
 * @param subffix Subffix.
 * @return True if the requested operation succeeds.
 */
bool Strings::EndWithNoCase(const std::string& str, const std::string& subffix) {
    int strLen = str.length(), suffixLen = subffix.length();

    /*
     * Check if the suffix is longer than the string.
     */
    if (suffixLen > strLen) {
        return false;
    }

    /*
     * Loop through the suffix.
     */
    for (int i = 0; i < suffixLen; ++i) {
        /*
         * Get the character at the end of the suffix.
         */
        auto firstValue = str[strLen - i - 1];

        /*
         * Get the character at the end of the substring.
         */
        auto secondValue = subffix[suffixLen - i - 1];

        /*
         * Check if the characters are the same.
         */
        if (firstValue == secondValue) {
            continue;
        }

        /*
         * Check if the characters are lowercase.
         */
        if (std::islower(firstValue)) {
            firstValue -= 32;
        }
        if (std::islower(firstValue)) {
            secondValue -= 32;
        }

        /*
         * Check if the characters are not the same.
         */
        if (firstValue != secondValue) {
            return false;
        }
    }

    return true;
}

/**
 * @brief Computes the end with no case result for geometry.
 * @param str Text to process.
 * @param subffix Subffix.
 * @return True if the requested operation succeeds.
 */
bool Strings::EndWithNoCase(const std::string& str, const char* subffix) {
    if (nullptr == subffix) {
        return false;
    }

    int strLen = str.length(), suffixLen = strlen(subffix);
    if (suffixLen > strLen) {
        return false;
    }

    for (int i = 0; i < suffixLen; ++i) {
        auto firstValue  = str[strLen - i - 1];
        auto secondValue = subffix[suffixLen - i - 1];
        if (firstValue == secondValue) {
            continue;
        }

        if (std::islower(firstValue)) {
            firstValue -= 32;
        }
        if (std::islower(firstValue)) {
            secondValue -= 32;
        }
        if (firstValue != secondValue) {
            return false;
        }
    }

    return false;
}

/**
 * @brief Checks whether the text ends with the supplied suffix.
 * @param str Text to process.
 * @param ch Char used for this operation.
 * @return True if the requested operation succeeds.
 */
bool Strings::EndWith(const std::string& str, const char ch) {
    return !str.empty() && str.back() == ch;
}

/**
 * @brief Divides the geometry at the specified location.
 * @param str Text to process.
 * @param delim Delim.
 * @param vec Vec.
 * @return True if the requested operation succeeds.
 */
bool Split(const std::string& str, const std::string& delim, std::vector<std::string>& vec) {
    if (str.empty() || delim.empty()) {
        /*
         * Empty string or delimiter string.
         */
        return false;
    }

    /*
     * Start at the beginning of the string.
     */
    auto first = std::cbegin(str);

    while (first != std::cend(str)) {
        const auto second =
            std::find_first_of(first, std::cend(str), std::cbegin(delim), std::cend(delim));

        if (first != second) {
            vec.emplace_back(first, second);
        }

        if (second == std::cend(str)) {
            break;
        }

        /*
         * Otherwise, move to the next character.
         */
        first = std::next(second);
    }

    return true;
}

}
