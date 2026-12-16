/**
 * @file key-store.h
 * @brief External, isolated per-file secret storage for cryptographic erasure.
 */

#ifndef STRATA_FS_KEY_STORE_H
#define STRATA_FS_KEY_STORE_H

#include <array>
#include <cerrno>
#include <string>

namespace XOS::Strata {

using Secret = std::array<unsigned char, 32>;

/**
 * @brief Implement with a trusted vault scoped to one volume. Return zero or a positive
 * errno. Never derive a deleted key from a master secret. Calls must not reenter the volume.
 */
class KeyStore {
public:

    /**
     * @brief Bind a provider without an allocation or virtual dispatch.
     * @param provider Backend borrowed until destruction unless owned is true.
     * @param owned True transfers a new-allocated backend to this wrapper.
     */
    template <typename Provider>
    explicit KeyStore(Provider* provider, bool owned = false) noexcept
        : backend_(provider),
          release_(owned ? +[](void* value) { delete static_cast<Provider*>(value); } : nullptr),
          create_([](void* state, const std::string& id, const Secret& key) noexcept {
              return static_cast<Provider*>(state)->Create(id, key);
          }),
          load_([](void* state, const std::string& id, Secret& key) noexcept {
              return static_cast<Provider*>(state)->Load(id, key);
          }),
          destroy_([](void* state, const std::string& id) noexcept {
              return static_cast<Provider*>(state)->Destroy(id);
          }) {
    }

    /**
     * @brief Release only explicitly adopted providers.
     */
    ~KeyStore() {
        if (release_) {
            release_(backend_);
        }
    }

    /**
     * @brief Prevent duplicate ownership.
     * @param other Source object.
     */
    KeyStore(const KeyStore& other) = delete;

    /**
     * @brief Prevent replacing a live provider.
     * @param other Source object.
     */
    KeyStore& operator=(const KeyStore& other) = delete;

    /**
     * @brief Install a unique secret without replacing an existing record.
     * @param id Opaque external key identifier.
     * @param key Secret bytes owned by the caller.
     * @return Zero on success or a positive errno.
     */
    [[nodiscard]] int Create(const std::string& id, const Secret& key) noexcept {
        return backend_ ? create_(backend_, id, key) : EINVAL;
    }

    /**
     * @brief Copy an existing secret from the trusted provider.
     * @param id Opaque external key identifier.
     * @param key Receives the requested secret without transferring vault ownership.
     * @return Zero on success or a positive errno.
     */
    [[nodiscard]] int Load(const std::string& id, Secret& key) noexcept {
        return backend_ ? load_(backend_, id, key) : EINVAL;
    }

    /**
     * @brief Permanently retire the identified external secret.
     * @param id Opaque external key identifier.
     * @return Zero on success or a positive errno.
     */
    [[nodiscard]] int Destroy(const std::string& id) noexcept {
        return backend_ ? destroy_(backend_, id) : EINVAL;
    }

private:

    /**
     * @brief Backend address, optional deleter and its type-specific invocation functions.
     */
    void* backend_;
    void (*release_)(void*);
    int (*create_)(void*, const std::string&, const Secret&) noexcept;
    int (*load_)(void*, const std::string&, Secret&) noexcept;
    int (*destroy_)(void*, const std::string&) noexcept;
};

}

#endif
