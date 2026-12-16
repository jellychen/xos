/**
 * @file identity.cc
 * @brief Persists an origin-scoped browser installation token.
 */

#include "../../identity.h"

#include <emscripten.h>

namespace XOS::HardwareCode {
namespace {

/**
 * @brief Retrieves the origin token or initializes it with Web Crypto.
 * @param output Writable destination for sixteen bytes.
 * @return One on success, zero when persistent storage or entropy is unavailable.
 */
EM_JS(int, LoadToken, (unsigned char* output), {
    try {
        const key = "xos.install.v1";
        let value = localStorage.getItem(key);
        if (value == null) {
            const bytes = crypto.getRandomValues(new Uint8Array(16));
            localStorage.setItem(key, btoa(String.fromCharCode.apply(null, bytes)));
            value = localStorage.getItem(key);
        }
        const decoded = atob(value);
        if (decoded.length != 16) {
            return 0;
        }
        for (let i = 0; i < 16; ++i) {
            HEAPU8[output + i] = decoded.charCodeAt(i);
        }
        return 1;
    } catch (error) {
        return 0;
    }
});
}

/**
 * @brief Derives an installation request on the browser main thread.
 * @param product Permanent product namespace.
 * @param hash Borrowed synchronous digest provider.
 * @return Origin-specific request or no value on storage failure.
 */
std::optional<Code> Read(std::string_view product, Hash& hash) noexcept {
    /*
     * Never substitute a session token when storage is disabled.
     */
    Identifier seed{};
    if (!LoadToken(seed.data())) {
        return {};
    }
    return Detail::FromInstallation(product, seed, hash);
}
}
