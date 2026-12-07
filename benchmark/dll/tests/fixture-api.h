/**
 * @file fixture-api.h
 * @brief Declares the interface shared by the loader test and its dynamic fixture.
 */

#ifndef XOS_DLL_TESTS_FIXTURE_API_H
#define XOS_DLL_TESTS_FIXTURE_API_H

/**
 * @brief Plugin object used to exercise a virtual call after explicit library unload.
 */
class FixtureObject {
public:

    /**
     * @brief Finish destroying the imported interface.
     */
    virtual ~FixtureObject() = default;

    /**
     * @brief Read a value from the plugin implementation.
     * @return Test value supplied by the dynamic fixture.
     */
    virtual int GetValue() const = 0;
};

#endif  // XOS_DLL_TESTS_FIXTURE_API_H
