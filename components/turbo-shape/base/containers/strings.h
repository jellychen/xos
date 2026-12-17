/**
 * @file strings.h
 * @brief Strings for geometry primitives.
 */

#ifndef TS_BASE_CONTAINERS_STRINGS_H
#define TS_BASE_CONTAINERS_STRINGS_H

#include "base/require.h"

namespace XOS::TS::Base {

/**
 * @brief Strings for geometry.
 */
class Strings final {
public:

    /**
     * @brief Removes leading and trailing whitespace in place.
     * @param str Text to process.
     */
    static void Trim(std::string& str);

    /**
     * @brief Returns a copy without leading and trailing whitespace.
     */
    static void TrimCopy(const std::string&, std::string&);

    /**
     * @brief Removes trailing whitespace in place.
     */
    static void RTrim(std::string&);

    /**
     * @brief Returns a copy without trailing whitespace.
     */
    static void RTrimCopy(const std::string&, std::string&);

    /**
     * @brief Removes leading whitespace in place.
     */
    static void LTrim(std::string&);

    /**
     * @brief Returns a copy without leading whitespace.
     */
    static void LTrimCopy(const std::string&, std::string&);

    /**
     * @brief Converts the input to lower.
     */
    static void ToLower(std::string&);

    /**
     * @brief Converts the input to lower copy.
     */
    static void ToLowerCopy(const std::string&, std::string&);

    /**
     * @brief Converts the input to upper.
     */
    static void ToUpper(std::string&);

    /**
     * @brief Converts the input to upper copy.
     */
    static void ToUpperCopy(const std::string&, std::string&);

    /**
     * @brief Tests equal for the supplied strings data.
     * @return True if the supplied values satisfy the test.
     */
    static bool Equal(const std::string&, const std::string&);

    /**
     * @brief Tests equal for the supplied strings data.
     * @return True if the supplied values satisfy the test.
     */
    static bool Equal(const std::string&, const char*);

    /**
     * @brief Tests equal no case for the supplied strings data.
     * @return True if the supplied values satisfy the test.
     */
    static bool EqualNoCase(const std::string&, const std::string&);

    /**
     * @brief Tests equal no case for the supplied strings data.
     * @return True if the supplied values satisfy the test.
     */
    static bool EqualNoCase(const std::string&, const char*);

    /**
     * @brief Checks whether the text begins with the supplied prefix.
     * @return True if the requested operation succeeds.
     */
    static bool StartWith(const std::string&, const std::string&);

    /**
     * @brief Checks whether the text begins with the supplied prefix.
     * @return True if the requested operation succeeds.
     */
    static bool StartWith(const std::string&, const char*);

    /**
     * @brief Retrieves the start with no case of the strings.
     * @return True if the requested operation succeeds.
     */
    static bool StartWithNoCase(const std::string&, const std::string&);

    /**
     * @brief Retrieves the start with no case of the strings.
     * @return True if the requested operation succeeds.
     */
    static bool StartWithNoCase(const std::string&, const char*);

    /**
     * @brief Checks whether the text begins with the supplied prefix.
     * @return True if the requested operation succeeds.
     */
    static bool StartWith(const std::string&, const char);

    /**
     * @brief Checks whether the text ends with the supplied suffix.
     * @return True if the requested operation succeeds.
     */
    static bool EndWith(const std::string&, const std::string&);

    /**
     * @brief Checks whether the text ends with the supplied suffix.
     * @return True if the requested operation succeeds.
     */
    static bool EndWith(const std::string&, const char*);

    /**
     * @brief Retrieves the end with no case of the strings.
     * @return True if the requested operation succeeds.
     */
    static bool EndWithNoCase(const std::string&, const std::string&);

    /**
     * @brief Retrieves the end with no case of the strings.
     * @return True if the requested operation succeeds.
     */
    static bool EndWithNoCase(const std::string&, const char*);

    /**
     * @brief Checks whether the text ends with the supplied suffix.
     * @return True if the requested operation succeeds.
     */
    static bool EndWith(const std::string&, const char);
};

}

#endif
