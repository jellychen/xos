/**
 * @file sample.h
 * @brief Pin an immutable shared payload until the final local owner releases this sample.
 */

#ifndef XOS_SME_SAMPLE_H
#define XOS_SME_SAMPLE_H

#include "message.h"

#include <memory>
#include <span>
#include <string_view>

namespace XOS::Sme {

namespace Detail {

class Session;
}

/**
 * @brief Pin an immutable shared payload until the final local owner releases this sample.
 * @details Move between threads with synchronization. Views expire at release or publication.
 */
class Sample final {
public:

    /**
     * @brief Transfer the lease without moving the payload.
     * @param other Source left empty.
     */
    Sample(Sample&& other) noexcept;

    /**
     * @brief Release any current lease and transfer another.
     * @param other Lease to consume.
     * @return This object.
     */
    Sample& operator=(Sample&& other) noexcept;

    /**
     * @brief Return this lease even after the owning port has been destroyed.
     */
    ~Sample();

    /**
     * @brief Borrow the immutable payload without copying.
     * @return Read view valid until this lease ends.
     */
    [[nodiscard]] std::span<const std::byte> Bytes() const noexcept;

    /**
     * @brief View the payload as length-delimited text without allocation or decoding.
     * @return Borrowed text valid until this sample is released.
     */
    [[nodiscard]] std::string_view Text() const noexcept;

    /**
     * @brief Inspect the header captured at receive time.
     * @return Header borrowed from this sample.
     */
    [[nodiscard]] const Message& Info() const noexcept;

private:

    friend class Detail::Session;

    /**
     * @brief Adopt a slot already reserved under the service guard.
     * @param session Session keeping the port and mapping alive.
     * @param slot Valid pool index.
     * @param info Local message header.
     */
    Sample(
        const std::shared_ptr<Detail::Session>& session,
        std::uint32_t                           slot,
        const Message&                          info) noexcept;

    /**
     * @brief Drop this reference exactly once.
     */
    void Release() noexcept;

    /**
     * @brief Owner of the mapped view, empty after transfer.
     */
    std::shared_ptr<Detail::Session> session_;

    /**
     * @brief Pool index valid while session_ is present.
     */
    std::uint32_t slot_;

    /**
     * @brief Private header snapshot independent of subsequent queue changes.
     */
    Message info_;
};

}  // namespace XOS::Sme

#endif  // XOS_SME_SAMPLE_H
