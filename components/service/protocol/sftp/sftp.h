/**
 * @file sftp.h
 * @brief Declares read-only virtual file operations for the SSH SFTP subsystem.
 */

#ifndef XOS_SERVICE_PROTOCOL_SFTP_SFTP_H
#define XOS_SERVICE_PROTOCOL_SFTP_SFTP_H

#include "../../service.h"

namespace XOS::Service::Detail {

/**
 * @brief Processes SFTP v3 against immutable application data.
 */
class SftpSession final {
public:

    /**
     * @brief Attach to a per-listener virtual file snapshot.
     * @param files Borrowed immutable file map, valid for the life of this session.
     */
    explicit SftpSession(const EventLoop::SftpFiles& files) : files_(files) {
    }

    /**
     * @brief Consume complete SFTP packets and queue their replies.
     * @param input Buffered SSH channel data.
     * @param output Queue for outgoing SSH channel data.
     * @return True while the SFTP channel can continue.
     */
    bool Process(std::string& input, std::string& output);

private:

    /**
     * @brief Process and frame one complete SFTP request.
     * @param request Packet body.
     * @return Response payload or empty when the protocol must terminate.
     */
    std::string Dispatch(std::string_view request);

    /**
     * @brief Stable file snapshot.
     */
    const EventLoop::SftpFiles& files_;
    /**
     * @brief Active handles to file paths.
     */
    std::unordered_map<std::string, std::string> handles_;
    /**
     * @brief Monotonically assigned handle.
     */
    std::uint32_t next_handle_ = 0;
    /**
     * @brief INIT/VERSION exchange completed.
     */
    bool ready_ = false;
};

}  // namespace XOS::Service::Detail

#endif  // XOS_SERVICE_PROTOCOL_SFTP_SFTP_H
