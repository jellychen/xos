/**
 * @file client.cc
 * @brief Runs signed or sealed SMB2/3 operations through libsmb2.
 */

#include "client.h"
#include "core/completion.h"
#include "core/curl-transfer.h"
#include "core/io-payload.h"
#include "core/io-task.h"
#include "core/io-wait.h"
#include "common/memory/endian.h"

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <poll.h>
#endif

#include <smb2/smb2.h>
#include <smb2/libsmb2.h>
#include <smb2/libsmb2-raw.h>

#include <algorithm>
#include <cerrno>
#include <cstdlib>
#include <fcntl.h>

namespace Net {
namespace {

using Clock = std::chrono::steady_clock;

/**
 * @brief Libsmb2 maintains an unsynchronized process-wide list of active contexts.
 */
constexpr auto kSmbAffinity = Detail::IoAffinity::SINGLE_SHARD;

/**
 * @brief Bound the amount of payload handled by a single read or write on the shared worker.
 */
constexpr std::uint32_t kMaxTransferChunk = 256 * 1024;

/**
 * @brief Bound the file path passed as a C string to libsmb2.
 * @param path Borrowed share-relative path.
 * @return Owned null-terminated path.
 */
std::string Path(std::string_view path) {
    if (path.size() > 32768 || path.find('\0') != std::string_view::npos) {
        throw std::invalid_argument("Invalid SMB share path");
    }
    return std::string(path);
}

/**
 * @brief Owns an SMB context and the completion state for its current command.
 */
class Session final {
public:

    /**
     * @brief Deadline and stop token shared by every step of this transfer.
     */
    Clock::time_point deadline_;
    Net::StopToken   stop_;

    /**
     * @brief Earlier command deadline used during negotiation and authentication.
     */
    Clock::time_point command_deadline_ = Clock::time_point::max();

    /**
     * @brief Require the server to select an SMB3 dialect when sealing is configured.
     */
    const bool require_encryption_;

    /**
     * @brief Last async operation's status and return data.
     */
    bool  done_     = false;
    int   status_   = 0;
    void* returned_ = nullptr;

    /**
     * @brief Context destroyed before the callback state to settle outstanding PDUs safely.
     */
    std::unique_ptr<smb2_context, decltype(&smb2_destroy_context)> context_{
        smb2_init_context(),
        smb2_destroy_context};

    /**
     * @brief Configure signing, optional encryption and account credentials.
     * @param options Transfer options.
     * @param deadline Total operation deadline.
     * @param stop Optional cancellation token.
     */
    Session(const TransferOptions& options, Clock::time_point deadline, Net::StopToken stop)
        : deadline_(deadline), stop_(stop), require_encryption_(options.require_tls_) {
        if (!context_) {
            throw std::bad_alloc();
        }
        smb2_set_sign(context_.get(), 1);
        if (require_encryption_) {
            smb2_set_version(context_.get(), SMB2_VERSION_ANY3);
            smb2_set_seal(context_.get(), 1);
        }
        smb2_set_user(context_.get(), options.username_.c_str());
        smb2_set_password(context_.get(), options.password_.c_str());
    }

    /**
     * @brief Receive a single completion from libsmb2.
     * @param context Library SMB session.
     * @param status Command result, including count for I/O commands.
     * @param data Command-specific optional value.
     * @param argument Current Session.
     */
    static void Complete(
        [[maybe_unused]] smb2_context* context,
        int                            status,
        void*                          data,
        void*                          argument) noexcept {
        auto& session     = *static_cast<Session*>(argument);
        session.status_   = status;
        session.returned_ = data;
        session.done_     = true;
    }

    /**
     * @brief Report a failed SMB operation.
     * @param status Library error value.
     * @throws Error If the status is negative.
     */
    void Check(int status) const {
        if (status == -ETIMEDOUT) {
            throw Error(ErrorKind::TIMEOUT, "SMB operation timed out");
        }
        if (status < 0) {
            const auto* detail = smb2_get_error(context_.get());
            throw Error(
                ErrorKind::TRANSPORT, detail && *detail ? detail : "SMB operation failed", status);
        }
    }

    /**
     * @brief Check the complete transfer deadline and caller cancellation.
     * @throws Error If the operation must stop.
     */
    void Active() const {
        if (stop_.stop_requested()) {
            throw Error(ErrorKind::CANCELLED, "SMB operation cancelled");
        }
        if (Clock::now() >= std::min(deadline_, command_deadline_)) {
            throw Error(ErrorKind::TIMEOUT, "SMB operation timed out");
        }
    }

    /**
     * @brief Translate the current libsmb2 descriptor and poll mask to libcurl interests.
     * @return Descriptor and the current read and write interests.
     */
    curl_waitfd Interests() const {
        const auto descriptor = smb2_get_fd(context_.get());
        if (descriptor == CURL_SOCKET_BAD) {
            throw Error(ErrorKind::TRANSPORT, "SMB command has no active socket");
        }
        const auto events    = smb2_which_events(context_.get());
        short      interests = 0;
        if (events & POLLIN) {
            interests |= CURL_WAIT_POLLIN;
        }
        if (events & POLLOUT) {
            interests |= CURL_WAIT_POLLOUT;
        }
        return {descriptor, interests, 0};
    }

    /**
     * @brief Drive the pending libsmb2 command when its socket or timer is ready.
     * @param state Reactor state whose interests may change after service.
     * @param context Session owning the command.
     * @return True when the command completed.
     */
    static bool Service(Detail::IoState& state, void* context) {
        auto& session = *static_cast<Session*>(context);
        if (!session.done_) {
            session.Active();
            short events = 0;
            if (state.events_ & CURL_WAIT_POLLIN) {
                events |= POLLIN;
            }
            if (state.events_ & CURL_WAIT_POLLOUT) {
                events |= POLLOUT;
            }
            session.Check(smb2_service(session.context_.get(), events));
            if (session.require_encryption_) {
                // Some servers reply with an SMB2 dialect even when only SMB3 was offered.
                const auto dialect = smb2_get_dialect(session.context_.get());
                if (dialect != 0 && dialect < SMB2_VERSION_0300) {
                    throw Error(ErrorKind::TRANSPORT, "SMB encryption requires an SMB3 dialect");
                }
            }
        }
        if (!session.done_) {
            state.socket_ = session.Interests();
            state.events_ = 0;
        }
        return session.done_;
    }

    /**
     * @brief Submit a command and resume its caller only after the library completes it.
     * @tparam Start Callable type that submits the command.
     * @param start Configured async libsmb2 operation.
     * @param deadline Optional deadline earlier than the overall transfer deadline.
     * @return Awaitable for the pending command.
     */
    template <typename Start>
    Detail::IoWait Run(Start start, Clock::time_point deadline = Clock::time_point::max()) {
        command_deadline_ = deadline;
        Active();
        returned_ = nullptr;
        done_     = false;
        Check(start());

        Detail::IoWait wait;
        // The peer uses a numeric address and libsmb2's internal command timer is disabled.
        // The reactor wakes on socket readiness, the deadline or caller cancellation.
        if (!done_) {
            wait.socket_ = Interests();
        }
        wait.wake_     = done_ ? Clock::now() : deadline;
        wait.progress_ = &Service;
        wait.context_  = this;
        return wait;
    }

    /**
     * @brief Validate the completed command and read its status.
     * @return Command status, including any transferred byte count.
     */
    int Result() const {
        Check(status_);
        return status_;
    }
};

/**
 * @brief Owns one incremental directory enumeration and its session.
 */
struct DirectoryListing {
    static constexpr std::uint32_t kPageBytes = 65535;

    std::vector<std::string>    names_;
    Detail::PayloadReservation reservation_{Detail::IoPayloadBudget()};
    std::size_t                remaining_;
    smb2_file_id               id_{};
    std::exception_ptr         failure_;
    // Destroy the context before the listing state used by pending callbacks.
    Session session_;

    DirectoryListing(const TransferOptions& options, Clock::time_point deadline, Net::StopToken stop)
        : remaining_(options.max_bytes_), session_(options, deadline, stop) {
    }

    /**
     * @brief Copy the open reply's identifier before libsmb2 releases its PDU.
     */
    static void Opened(smb2_context* context, int status, void* data, void* argument) noexcept {
        auto& listing = *static_cast<DirectoryListing*>(argument);
        if (status == SMB2_STATUS_SUCCESS) {
            if (data) {
                const auto& reply = *static_cast<const smb2_create_reply*>(data);
                std::copy(std::begin(reply.file_id), std::end(reply.file_id), listing.id_);
            } else {
                status = static_cast<int>(SMB2_STATUS_UNSUCCESSFUL);
            }
        }
        Session::Complete(context, status, nullptr, &listing.session_);
    }

    /**
     * @brief Validate and retain names from one reply before its receive buffer is reused.
     */
    static void ReadPage(smb2_context* context, int status, void* data, void* argument) noexcept {
        auto& listing = *static_cast<DirectoryListing*>(argument);
        if (status == SMB2_STATUS_SUCCESS) {
            try {
                const auto* reply = static_cast<const smb2_query_directory_reply*>(data);
                if (!reply || !reply->output_buffer || reply->output_buffer_length == 0 ||
                    reply->output_buffer_length > kPageBytes) {
                    throw Error(ErrorKind::TRANSPORT, "Invalid SMB directory page length");
                }
                listing.Append(context, {reply->output_buffer, reply->output_buffer_length});
            } catch (...) {
                listing.failure_ = std::current_exception();
            }
        }
        Session::Complete(context, status, nullptr, &listing.session_);
    }

    /**
     * @brief Check each record boundary and enforce the listing budget before retaining its name.
     */
    void Append(smb2_context* context, std::span<std::uint8_t> page) {
        constexpr std::size_t kHeader         = SMB2_FILEID_FULL_DIRECTORY_INFORMATION_SIZE;
        constexpr std::size_t kNameSizeOffset = 60;
        for (;;) {
            session_.Active();
            if (page.size() < kHeader) {
                throw Error(ErrorKind::TRANSPORT, "Incomplete SMB directory entry");
            }
            const auto next     = *XOS::Common::ReadLittleEndian<std::uint32_t>(page);
            const auto nameSize =
                *XOS::Common::ReadLittleEndian<std::uint32_t>(page.subspan(kNameSizeOffset));
            const auto size     = next ? static_cast<std::size_t>(next) : page.size();
            if (size < kHeader || size > page.size() || nameSize == 0 || nameSize % 2 ||
                nameSize > size - kHeader || (next && page.size() - next < kHeader) ||
                reinterpret_cast<std::uintptr_t>(page.data() + kHeader) % alignof(std::uint16_t)) {
                throw Error(ErrorKind::TRANSPORT, "Invalid SMB directory entry boundaries");
            }
            smb2_iovec vec{.buf = page.data(), .len = size, .free = nullptr};
            smb2_fileidfulldirectoryinformation entry{};
            const auto decoded = smb2_decode_fileidfulldirectoryinformation(context, &entry, &vec);
            const std::unique_ptr<char, decltype(&std::free)> name(
                const_cast<char*>(entry.name), std::free);
            if (decoded != 0 || !name) {
                throw Error(ErrorKind::TRANSPORT, "Invalid SMB directory entry name");
            }
            const std::string_view text(name.get());
            const auto             bytes = text.size() + sizeof(std::string);
            if (bytes > remaining_) {
                throw Error(ErrorKind::RESPONSE_TOO_LARGE, "SMB listing exceeded the byte limit");
            }
            if (!reservation_.TryAdd(bytes)) {
                throw Error(ErrorKind::BACKPRESSURE, "Network download payload budget reached");
            }
            remaining_ -= bytes;
            names_.emplace_back(text);
            if (!next) {
                return;
            }
            page = page.subspan(next);
        }
    }

    /**
     * @brief Queue a raw SMB command using the existing reactor wait and cancellation path.
     */
    int Queue(smb2_pdu* command) const {
        if (!command) {
            return -EIO;
        }
        smb2_queue_pdu(session_.context_.get(), command);
        return 0;
    }

    /**
     * @brief Surface receiver failures and raw NT status after a command completes.
     */
    void Check(const char* operation) const {
        if (failure_) {
            std::rethrow_exception(failure_);
        }
        const auto status = static_cast<std::uint32_t>(session_.status_);
        if (status != SMB2_STATUS_SUCCESS) {
            const auto error = -nterror_to_errno(status);
            if (error == -ETIMEDOUT) {
                session_.Check(error);
            }
            throw Error(
                ErrorKind::TRANSPORT, std::string(operation) + ": " + nterror_to_str(status),
                error);
        }
    }
};

}  // namespace

/**
 * @brief Stores connection parameters and opens authenticated SMB sessions.
 */
struct SmbClient::Impl {
    /**
     * @brief Numeric server with port, share name and account options.
     */
    std::string     server_, share_;
    TransferOptions options_;

    /**
     * @brief Connect to the configured share with a bounded deadline.
     * @param session Transfer session to initialize.
     * @return Awaitable for connection and authentication.
     */
    Detail::IoWait Connect(Session& session) const {
        return session.Run(
            [&] {
                return smb2_connect_share_async(
                    session.context_.get(),
                    server_.c_str(),
                    share_.c_str(),
                    options_.username_.c_str(),
                    &Session::Complete,
                    &session);
            },
            Detail::Deadline(options_.connect_timeout_));
    }

    /**
     * @brief Read a file using asynchronous SMB commands.
     * @param impl Shared connection parameters.
     * @param target Owned share-relative path.
     * @param deadline Total operation deadline.
     * @param stop Caller cancellation token.
     * @return Task containing the downloaded bytes.
     */
    static Detail::IoTask<std::string> Download(
        std::shared_ptr<const Impl> impl,
        std::string                 target,
        Clock::time_point           deadline,
        Net::StopToken             stop);

    /**
     * @brief Replace a file using asynchronous SMB commands.
     * @param impl Shared connection parameters.
     * @param target Owned share-relative path.
     * @param payload File contents.
     * @param deadline Total operation deadline.
     * @param stop Caller cancellation token.
     * @return Task for upload completion.
     */
    static Detail::IoTask<void> Upload(
        std::shared_ptr<const Impl> impl,
        std::string                 target,
        Detail::IoPayload           payload,
        Clock::time_point           deadline,
        Net::StopToken             stop);

    /**
     * @brief Collect the entries of a directory using asynchronous SMB commands.
     * @param impl Shared connection parameters.
     * @param target Owned share-relative path.
     * @param deadline Total operation deadline.
     * @param stop Caller cancellation token.
     * @return Task containing entry names.
     */
    static Detail::IoTask<std::vector<std::string>> List(
        std::shared_ptr<const Impl> impl,
        std::string                 target,
        Clock::time_point           deadline,
        Net::StopToken             stop);
};

/**
 * @brief Configure the SMB share, transport limits and user credentials.
 * @param address Numeric IPv4 or IPv6 address.
 * @param share Share name on the server.
 * @param options Credentials, limits and optional SMB3 encryption mode.
 * @param port SMB server TCP port.
 */
SmbClient::SmbClient(
    std::string_view address,
    std::string_view share,
    TransferOptions  options,
    std::uint16_t    port) {
    Detail::ValidateTransferOptions(options);
    if (share.empty() || share.find_first_of("/\\") != std::string_view::npos ||
        share.find('\0') != std::string_view::npos ||
        address.find('\0') != std::string_view::npos || options.username_.empty() || port == 0) {
        throw std::invalid_argument("SMB requires an explicit share, port and authenticated user");
    }
    Detail::InitializeCurl();
    const std::string host(address);
    in_addr           v4{};
    in6_addr          v6{};
    const bool        ipv6 = inet_pton(AF_INET6, host.c_str(), &v6) == 1;
    if (!ipv6 && inet_pton(AF_INET, host.c_str(), &v4) != 1) {
        throw std::invalid_argument("SMB server must be a numeric IP address");
    }
    const auto server = (ipv6 ? "[" + host + "]" : host) + ":" + std::to_string(port);
    impl_ = std::make_shared<const Impl>(Impl{server, std::string(share), std::move(options)});
}

/**
 * @brief Download file bytes from the configured share.
 * @param impl Shared connection parameters.
 * @param target Owned share-relative path.
 * @param deadline Total operation deadline.
 * @param stop Caller cancellation token.
 * @return Task containing the downloaded bytes.
 */
Detail::IoTask<std::string> SmbClient::Impl::Download(
    std::shared_ptr<const Impl> impl,
    std::string                 target,
    Clock::time_point           deadline,
    Net::StopToken             stop) {
    Detail::PayloadReservation reservation(Detail::IoPayloadBudget());
    smb2_stat_64               info{};
    std::string                output;
    Session                    session(impl->options_, deadline, stop);
    co_await impl->Connect(session);
    session.Result();
    auto* context = session.context_.get();
    co_await session.Run([&] {
        return smb2_open_async(context, target.c_str(), O_RDONLY, &Session::Complete, &session);
    });
    session.Result();
    auto* file = static_cast<smb2fh*>(session.returned_);
    if (!file) {
        throw Error(ErrorKind::TRANSPORT, "SMB file download did not obtain a handle");
    }
    co_await session.Run(
        [&] { return smb2_fstat_async(context, file, &info, &Session::Complete, &session); });
    session.Result();
    if (info.smb2_size > impl->options_.max_bytes_) {
        throw Error(ErrorKind::RESPONSE_TOO_LARGE, "SMB file exceeded the byte limit");
    }

    // Read the known file size inside this handle without an extra request at EOF.
    const auto expected = static_cast<std::size_t>(info.smb2_size);
    if (!reservation.TryAdd(expected)) {
        throw Error(ErrorKind::BACKPRESSURE, "Network download payload budget reached");
    }
    const auto chunk = std::min(kMaxTransferChunk, smb2_get_max_read_size(context));
    if (expected != 0 && chunk == 0) {
        throw Error(ErrorKind::TRANSPORT, "SMB server advertised a zero read size");
    }
    output.reserve(expected);
    std::size_t received = 0;
    while (received < expected) {
        const auto requested = std::min<std::size_t>(chunk, expected - received);
        output.resize(received + requested);
        co_await session.Run([&] {
            return smb2_read_async(
                context,
                file,
                reinterpret_cast<std::uint8_t*>(output.data() + received),
                static_cast<std::uint32_t>(requested),
                &Session::Complete,
                &session);
        });
        const auto count = static_cast<std::size_t>(session.Result());
        if (count == 0 || count > requested) {
            throw Error(ErrorKind::TRANSPORT, "SMB download returned an unexpected file length");
        }
        received += count;
    }
    co_await session.Run(
        [&] { return smb2_close_async(context, file, &Session::Complete, &session); });
    session.Result();
    co_return output;
}

/**
 * @brief Replace a remote file and send the supplied bytes.
 * @param impl Shared connection parameters.
 * @param target Owned share-relative path.
 * @param payload File contents.
 * @param deadline Total operation deadline.
 * @param stop Caller cancellation token.
 * @return Task for upload completion.
 */
Detail::IoTask<void> SmbClient::Impl::Upload(
    std::shared_ptr<const Impl> impl,
    std::string                 target,
    Detail::IoPayload           payload,
    Clock::time_point           deadline,
    Net::StopToken             stop) {
    auto    bytes = payload.View();
    Session session(impl->options_, deadline, stop);
    co_await impl->Connect(session);
    session.Result();
    auto* context = session.context_.get();
    co_await session.Run([&] {
        return smb2_open_async(
            context, target.c_str(), O_WRONLY | O_CREAT | O_TRUNC, &Session::Complete, &session);
    });
    session.Result();
    auto* file = static_cast<smb2fh*>(session.returned_);
    if (!file) {
        throw Error(ErrorKind::TRANSPORT, "SMB file upload did not obtain a handle");
    }
    const auto chunk = std::min(kMaxTransferChunk, smb2_get_max_write_size(context));
    if (!bytes.empty() && chunk == 0) {
        throw Error(ErrorKind::TRANSPORT, "SMB server advertised a zero write size");
    }
    while (!bytes.empty()) {
        const auto count = static_cast<std::uint32_t>(std::min<std::size_t>(chunk, bytes.size()));
        co_await session.Run([&] {
            return smb2_write_async(
                context,
                file,
                reinterpret_cast<const std::uint8_t*>(bytes.data()),
                count,
                &Session::Complete,
                &session);
        });
        const auto sent = static_cast<std::uint32_t>(session.Result());
        if (sent == 0 || sent > count) {
            throw Error(ErrorKind::TRANSPORT, "SMB upload stopped making progress");
        }
        bytes.remove_prefix(sent);
    }
    co_await session.Run(
        [&] { return smb2_close_async(context, file, &Session::Complete, &session); });
    session.Result();
    co_return std::monostate{};
}

/**
 * @brief Collect directory names from the configured share.
 * @param impl Shared connection parameters.
 * @param target Owned share-relative path.
 * @param deadline Total operation deadline.
 * @param stop Caller cancellation token.
 * @return Task containing entry names.
 */
Detail::IoTask<std::vector<std::string>> SmbClient::Impl::List(
    std::shared_ptr<const Impl> impl,
    std::string                 target,
    Clock::time_point           deadline,
    Net::StopToken             stop) {
    DirectoryListing listing(impl->options_, deadline, stop);
    auto& session = listing.session_;
    co_await impl->Connect(session);
    session.Result();
    auto* context = session.context_.get();
    smb2_create_request open{};
    open.requested_oplock_level = SMB2_OPLOCK_LEVEL_NONE;
    open.impersonation_level   = SMB2_IMPERSONATION_IMPERSONATION;
    open.desired_access        = SMB2_FILE_LIST_DIRECTORY | SMB2_FILE_READ_ATTRIBUTES;
    open.file_attributes       = SMB2_FILE_ATTRIBUTE_DIRECTORY;
    open.share_access          = SMB2_FILE_SHARE_READ | SMB2_FILE_SHARE_WRITE;
    open.create_disposition    = SMB2_FILE_OPEN;
    open.create_options        = SMB2_FILE_DIRECTORY_FILE;
    open.name                  = target.c_str();
    co_await session.Run([&] {
        return listing.Queue(
            smb2_cmd_create_async(context, &open, &DirectoryListing::Opened, &listing));
    });
    listing.Check("SMB directory open failed");

    smb2_query_directory_request query{};
    query.file_information_class = SMB2_FILE_ID_FULL_DIRECTORY_INFORMATION;
    query.output_buffer_length   = DirectoryListing::kPageBytes;
    query.name                   = "*";
    std::copy(std::begin(listing.id_), std::end(listing.id_), query.file_id);
    for (;;) {
        co_await session.Run([&] {
            return listing.Queue(smb2_cmd_query_directory_async(
                context, &query, &DirectoryListing::ReadPage, &listing));
        });
        const auto status = static_cast<std::uint32_t>(session.status_);
        if (status == SMB2_STATUS_NO_MORE_FILES ||
            (status == SMB2_STATUS_NO_SUCH_FILE && listing.names_.empty())) {
            break;
        }
        listing.Check("SMB directory query failed");
    }

    smb2_close_request close{};
    close.flags = SMB2_CLOSE_FLAG_POSTQUERY_ATTRIB;
    std::copy(std::begin(listing.id_), std::end(listing.id_), close.file_id);
    co_await session.Run([&] {
        return listing.Queue(smb2_cmd_close_async(context, &close, &Session::Complete, &session));
    });
    listing.Check("SMB directory close failed");
    // The high-level libsmb2 listing previously returned entries in reverse wire order.
    std::reverse(listing.names_.begin(), listing.names_.end());
    co_return std::move(listing.names_);
}

/**
 * @brief Download file bytes from the configured share.
 * @param path Path relative to the share.
 * @param stop Optional cancellation token.
 * @return File bytes.
 */
std::string SmbClient::Download(std::string_view path, Net::StopToken stop) const {
    return DownloadAsync(path, stop).get();
}

/**
 * @brief Download file bytes asynchronously.
 * @param path Path relative to the share copied before returning.
 * @param stop Optional cancellation token.
 * @return Future for owned file contents.
 */
std::future<std::string> SmbClient::DownloadAsync(std::string_view path, Net::StopToken stop)
    const {
    return Detail::SubmitFuture<std::string>([&](auto completion) {
        StartDownload(path, stop, std::move(completion));
    });
}

/**
 * @brief Submit the operation and dispatch its result on the shared Net callback thread.
 * @param path Relative path copied before returning.
 * @param onComplete Owned callback for the completed outcome.
 * @param stop Optional cancellation token.
 * @return Future for callback dispatch.
 */
std::future<void> SmbClient::DownloadWithCallback(
    std::string_view path,
    AsyncCallback<std::string> onComplete,
    Net::StopToken stop) const {
    return Detail::SubmitCallback<std::string>(std::move(onComplete), [&](auto completion) {
        StartDownload(path, stop, std::move(completion));
    });
}

/**
 * @brief Submit with the selected completion.
 * @param path Relative path copied before returning.
 * @param stop Optional cancellation token.
 * @param completion Owned result endpoint.
 */
void SmbClient::StartDownload(
    std::string_view path,
    Net::StopToken stop,
    Detail::Completion<std::string> completion) const {
    const auto deadline = Detail::Deadline(impl_->options_.timeout_);
    Impl::Download(impl_, Path(path), deadline, stop).Start(std::move(completion), deadline, stop, kSmbAffinity);
}

/**
 * @brief Open or replace a file and upload the supplied bytes.
 * @param path Path relative to the share.
 * @param bytes File contents.
 * @param stop Optional cancellation token.
 */
void SmbClient::Upload(std::string_view path, std::string_view bytes, Net::StopToken stop) const {
    if (bytes.size() > impl_->options_.max_bytes_) {
        throw std::invalid_argument("SMB upload exceeds the byte limit");
    }
    const auto deadline = Detail::Deadline(impl_->options_.timeout_);
    Impl::Upload(impl_, Path(path), Detail::IoPayload(bytes), deadline, stop)
        .Start(deadline, stop, kSmbAffinity)
        .get();
}

/**
 * @brief Upload a file asynchronously.
 * @param path Share-relative path copied into the operation.
 * @param bytes File contents copied into the operation.
 * @param stop Optional cancellation token.
 * @return Future for upload completion.
 */
std::future<void>
SmbClient::UploadAsync(std::string_view path, std::string_view bytes, Net::StopToken stop) const {
    return Detail::SubmitFuture<void>([&](auto completion) {
        StartUpload(path, bytes, stop, std::move(completion));
    });
}

/**
 * @brief Submit the operation and dispatch its result on the shared Net callback thread.
 * @param path Relative path copied before returning.
 * @param bytes File content copied before returning.
 * @param onComplete Owned callback for the completed outcome.
 * @param stop Optional cancellation token.
 * @return Future for callback dispatch.
 */
std::future<void> SmbClient::UploadWithCallback(
    std::string_view path,
    std::string_view bytes,
    AsyncCallback<void> onComplete,
    Net::StopToken stop) const {
    return Detail::SubmitCallback<void>(std::move(onComplete), [&](auto completion) {
        StartUpload(path, bytes, stop, std::move(completion));
    });
}

/**
 * @brief Submit with the selected completion.
 * @param path Relative path copied before returning.
 * @param bytes File content copied before returning.
 * @param stop Optional cancellation token.
 * @param completion Owned result endpoint.
 */
void SmbClient::StartUpload(
    std::string_view path,
    std::string_view bytes,
    Net::StopToken stop,
    Detail::Completion<void> completion) const {
    if (bytes.size() > impl_->options_.max_bytes_) {
        throw std::invalid_argument("SMB upload exceeds the byte limit");
    }
    const auto deadline = Detail::Deadline(impl_->options_.timeout_);
    Impl::Upload(impl_, Path(path), Detail::IoPayload::Copy(bytes), deadline, stop)
        .Start(std::move(completion), deadline, stop, kSmbAffinity);
}

/**
 * @brief Read directory names from the configured share.
 * @param path Directory path relative to the share.
 * @param stop Optional cancellation token.
 * @return Entry names returned by the server.
 */
std::vector<std::string> SmbClient::List(std::string_view path, Net::StopToken stop) const {
    return ListAsync(path, stop).get();
}

/**
 * @brief List a directory asynchronously.
 * @param path Directory path copied into the operation.
 * @param stop Optional cancellation token.
 * @return Future for the directory entries.
 */
std::future<std::vector<std::string>> SmbClient::ListAsync(
    std::string_view path,
    Net::StopToken  stop) const {
    return Detail::SubmitFuture<std::vector<std::string>>([&](auto completion) {
        StartList(path, stop, std::move(completion));
    });
}

/**
 * @brief Submit the operation and dispatch its result on the shared Net callback thread.
 * @param onComplete Owned callback for the completed outcome.
 * @param path Directory path copied before returning.
 * @param stop Optional cancellation token.
 * @return Future for callback dispatch.
 */
std::future<void> SmbClient::ListWithCallback(
    AsyncCallback<std::vector<std::string>> onComplete,
    std::string_view path,
    Net::StopToken stop) const {
    return Detail::SubmitCallback<std::vector<std::string>>(std::move(onComplete), [&](auto completion) {
        StartList(path, stop, std::move(completion));
    });
}

/**
 * @brief Submit with the selected completion.
 * @param path Directory path copied before returning.
 * @param stop Optional cancellation token.
 * @param completion Owned result endpoint.
 */
void SmbClient::StartList(
    std::string_view path,
    Net::StopToken stop,
    Detail::Completion<std::vector<std::string>> completion) const {
    const auto deadline = Detail::Deadline(impl_->options_.timeout_);
    Impl::List(impl_, Path(path), deadline, stop).Start(std::move(completion), deadline, stop, kSmbAffinity);
}

}  // namespace Net
