/**
 * @file mac.h
 * @brief Provider-backed incremental message authentication codes.
 */

#ifndef XOS_CRYPTO_MAC_H
#define XOS_CRYPTO_MAC_H

#include "crypto-features.h"

#if XOS_CRYPTO_HAS_MAC
#include "bytes.h"

#include <memory>
#include <optional>

namespace XOS::Crypto {

/**
 * @brief Owns a MAC context and accepts sequential updates on one thread.
 */
class Mac {
public:

    /**
     * @brief Starts a MAC operation.
     * @param algorithm MAC name, such as HMAC, CMAC, POLY1305, or KMAC128.
     * @param key Secret key bytes.
     * @param digest Digest name for HMAC.
     * @param cipher Cipher name for CMAC or GMAC.
     * @param iv IV for GMAC.
     * @param custom Customization string for KMAC.
     * @param outputLength Optional tag length for variable-length MACs.
     */
    Mac(std::string_view           algorithm,
        ByteView                   key,
        std::string_view           digest       = {},
        std::string_view           cipher       = {},
        ByteView                   iv           = {},
        ByteView                   custom       = {},
        std::optional<std::size_t> outputLength = {});
    ~Mac();
    Mac(Mac&&) noexcept;
    Mac& operator=(Mac&&) noexcept;

    /**
     * @brief Adds a message fragment.
     * @param data Fragment to authenticate.
     * @return This MAC.
     */
    Mac& Update(ByteView data);

    /**
     * @brief Finalizes the MAC once.
     * @return Raw authentication tag.
     */
    [[nodiscard]] Bytes Final();

private:

    struct State;
    std::unique_ptr<State> state_;
};

}  // namespace XOS::Crypto
#endif

#endif
