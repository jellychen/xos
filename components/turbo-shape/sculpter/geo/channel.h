/**
 * @file channel.h
 * @brief Temporary typed view onto a sculpt attribute's COW pages.
 */
#ifndef TS_SCULPTER_GEO_CHANNEL_H
#define TS_SCULPTER_GEO_CHANNEL_H
#include "base/mem/cow-segments-container.h"
#include <type_traits>

namespace XOS::TS::Sculpter::Detail {

inline constexpr size_t kSculptPage = 512;
template <class T>
using Pages = Base::Storage::CowSegmentsContainer<T, kSculptPage>;

/** @brief Read operations never detach a page, even on a writable candidate. */
template <class T>
struct Channel {
    using Value                                                            = std::remove_const_t<T>;
    using Storage                                                          = Pages<Value>;
    std::conditional_t<std::is_const_v<T>, const Storage*, Storage*> data_ = nullptr;

    /** @brief An empty directory means the channel is absent. */
    explicit operator bool() const noexcept {
        return data_ && data_->size();
    }

    /** @brief Read the slot named by a vertex or polygon handle. */
    [[nodiscard]] const Value& operator[](auto handle) const {
        return data_->Ref(handle.Index());
    }

    /** @brief Replace a single slot, detaching only its page. */
    void Set(auto handle, const Value& value)
        requires(!std::is_const_v<T>)
    {
        data_->Set(handle.Index(), value);
    }
};
}
#endif
