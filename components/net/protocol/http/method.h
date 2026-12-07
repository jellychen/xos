/**
 * @file method.h
 * @brief HTTP request methods supported by the client.
 */

#ifndef NXR_NET_PROTOCOL_HTTP_METHOD_H
#define NXR_NET_PROTOCOL_HTTP_METHOD_H

// Windows headers define DELETE as an access mask. Keep the legacy enum spelling
// while leaving the caller's macro available after this header.
#pragma push_macro("DELETE")
#undef DELETE

namespace Net {

/**
 * @brief An HTTP verb selected for an individual request.
 */
enum class Method {
    /**
     * @brief Retrieve a representation.
     */
    GET,

    /**
     * @brief Retrieve response metadata without the body.
     */
    HEAD,

    /**
     * @brief Submit a request body for processing.
     */
    POST,

    /**
     * @brief Replace the target representation.
     */
    PUT,

    /**
     * @brief Apply a partial update.
     */
    PATCH,

    /**
     * @brief Remove the target resource.
     */
    DELETE,

    /**
     * @brief Query communication options for the target.
     */
    OPTIONS,

    /**
     * @name Source compatibility with earlier enum spellings
     */
    /// @{
    Get     = GET,
    Head    = HEAD,
    Post    = POST,
    Put     = PUT,
    Patch   = PATCH,
    Delete  = DELETE,
    Options = OPTIONS,

    /// @}
};

}  // namespace Net

#pragma pop_macro("DELETE")

#endif  // NXR_NET_PROTOCOL_HTTP_METHOD_H
