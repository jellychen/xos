/**
 * @file wayland-clipboard.cc
 * @brief Transfers UTF-8 clipboard data through Wayland's native data device protocol.
 */

#include "wayland-clipboard.h"

#include "wayland-window.h"
#include "xdg-shell.h"
#include "../file-uri-list.h"

#include "../../../unicode.h"

#include <algorithm>
#include <array>
#include <cerrno>
#include <csignal>
#include <fcntl.h>
#include <pthread.h>
#include <unistd.h>
#include <utility>

namespace XOS::UI::Detail {
namespace {

/**
 * @brief Time allowed between successful chunks of a clipboard transfer.
 */
constexpr auto kTransferTimeout = std::chrono::seconds(5);

/**
 * @brief Maximum simultaneous pipe transfers managed by one desktop session.
 */
constexpr std::size_t kMaxTransfers = 16;

/**
 * @brief Plain-text data types recognized from native Wayland applications.
 */
constexpr const char* kFormats[] = {"text/plain;charset=utf-8", "UTF8_STRING", "text/plain"};

/**
 * @brief Set nonblocking mode while preserving the descriptor's existing flags.
 * @param fd Owned or borrowed native descriptor.
 * @return True if the status flags could be updated.
 */
bool MakeNonblocking(int fd) noexcept {
    const auto flags = fcntl(fd, F_GETFL);
    return flags >= 0 && fcntl(fd, F_SETFL, flags | O_NONBLOCK) == 0;
}

/**
 * @brief Allocate a clipboard pipe with close-on-exec descriptors.
 * @param fd Output pair of read and write descriptors.
 * @return True when both descriptors are live.
 */
bool OpenPipe(int (&fd)[2]) noexcept {
#if defined(__linux__)
    return pipe2(fd, O_CLOEXEC) == 0;
#else
    if (pipe(fd) != 0) {
        return false;
    }
    if (fcntl(fd[0], F_SETFD, FD_CLOEXEC) != 0 || fcntl(fd[1], F_SETFD, FD_CLOEXEC) != 0) {
        close(fd[0]);
        close(fd[1]);
        return false;
    }
    return true;
#endif
}

/**
 * @brief Write a bounded pipe chunk without delivering SIGPIPE to application code.
 * @param fd Clipboard pipe supplied by the compositor.
 * @param bytes Borrowed bytes to write.
 * @param size Maximum byte count for this write.
 * @return Bytes transferred, or minus one with errno set.
 */
ssize_t WritePipe(int fd, const char* bytes, std::size_t size) noexcept {
    sigset_t signals;
    sigset_t previous;
    sigemptyset(&signals);
    sigaddset(&signals, SIGPIPE);
    const int maskError = pthread_sigmask(SIG_BLOCK, &signals, &previous);
    if (maskError != 0) {
        errno = maskError;
        return -1;
    }

    sigset_t   pending{};
    const bool alreadyPending = sigpending(&pending) == 0 && sigismember(&pending, SIGPIPE) == 1;
    const auto result         = write(fd, bytes, size);
    const int  error          = errno;
    if (result < 0 && error == EPIPE && !alreadyPending && sigpending(&pending) == 0 &&
        sigismember(&pending, SIGPIPE) == 1) {
        /*
         * Consume only the signal created by this specific failed pipe write.
         */
        int signalNumber = 0;
        sigwait(&signals, &signalNumber);
    }
    pthread_sigmask(SIG_SETMASK, &previous, nullptr);
    errno = error;
    return result;
}

}

/**
 * @brief Release transfer descriptors while the native display is still available.
 */
WaylandClipboard::~WaylandClipboard() {
    Reset(false);
    if (drag_manager_) {
        wl_proxy_marshal_flags(drag_manager_, 0, nullptr, 1, WL_MARSHAL_FLAG_DESTROY);
    }
    if (manager_) {
        wl_data_device_manager_destroy(manager_);
    }
}

/**
 * @brief Bind data-device protocol v3 for clipboard transfer and copy-only file drops.
 * @param registry Borrowed Wayland protocol registry.
 * @param id Manager global name.
 * @param version Compositor's available version.
 */
void WaylandClipboard::Bind(wl_registry* registry, std::uint32_t id, std::uint32_t version) {
    if (!manager_) {
        manager_    = static_cast<wl_data_device_manager*>(wl_registry_bind(
            registry, id, &wl_data_device_manager_interface, std::min(3u, version)));
        manager_id_ = id;
        BindSeat();
    }
}

/**
 * @brief Drop the clipboard if the compositor removes its advertised data-device manager.
 * @param id Removed global name.
 */
void WaylandClipboard::Remove(std::uint32_t id) {
    if (drag_manager_ && drag_manager_id_ == id) {
        wl_proxy_marshal_flags(drag_manager_, 0, nullptr, 1, WL_MARSHAL_FLAG_DESTROY);
        drag_manager_ = nullptr;
    }
    if (manager_ && id == manager_id_) {
        Reset(true);
        wl_data_device_manager_destroy(std::exchange(manager_, nullptr));
    }
}

/**
 * @brief Recreate the clipboard device after a seat change.
 * @param seat Borrowed active seat.
 */
void WaylandClipboard::SetSeat(wl_seat* seat) {
    if (seat != seat_) {
        Reset(true);
        seat_ = seat;
        BindSeat();
    }
}

/**
 * @brief Record the input event that authorizes publishing client clipboard data.
 * @param serial Compositor-issued input serial.
 */
void WaylandClipboard::SetSerial(std::uint32_t serial) noexcept {
    serial_ = serial;
}

/**
 * @brief Offer plain text using the current keyboard or pointer input serial.
 * @param text Portable UTF-16 text.
 * @return True if the selection change was submitted.
 */
bool WaylandClipboard::SetText(std::u16string_view text) {
    if (!device_ || !serial_) {
        return false;
    }
    auto encoded = ToUtf8(text);
    if (encoded.empty() || encoded.size() > kClipboardByteLimit) {
        return false;
    }
    auto  bytes  = std::make_shared<const std::string>(std::move(encoded));
    auto* source = wl_data_device_manager_create_data_source(manager_);
    if (!source) {
        return false;
    }

    static const wl_data_source_listener kSourceListener = [] {
        wl_data_source_listener listener{};
        listener.target = [](void*, wl_data_source*, const char*) {};
        listener.send   = [](void* data, wl_data_source* source, const char*, int fd) {
            auto& self = *static_cast<WaylandClipboard*>(data);
            if (source != self.source_ || !self.text_ || self.transfers_.size() >= kMaxTransfers ||
                !MakeNonblocking(fd)) {
                close(fd);
                return;
            }
            Transfer transfer;
            transfer.outgoing_ = self.text_;
            transfer.deadline_ = std::chrono::steady_clock::now() + kTransferTimeout;
            self.transfers_.emplace(fd, std::move(transfer));
        };
        listener.cancelled = [](void* data, wl_data_source* source) {
            auto& self = *static_cast<WaylandClipboard*>(data);
            if (source == self.source_) {
                wl_data_source_destroy(std::exchange(self.source_, nullptr));
                self.text_.reset();
            }
        };
        return listener;
    }();
    wl_data_source_add_listener(source, &kSourceListener, this);
    for (const auto* format : kFormats) {
        wl_data_source_offer(source, format);
    }
    auto* previous = std::exchange(source_, source);
    text_          = std::move(bytes);
    wl_data_device_set_selection(device_, source_, serial_);
    if (previous) {
        wl_data_source_destroy(previous);
    }
    return true;
}

/**
 * @brief Read the selected clipboard offer without waiting for a foreign application.
 * @param callback Result callback.
 * @return True for an accepted request.
 */
bool WaylandClipboard::RequestText(ClipboardTextCallback callback) {
    if (!device_) {
        return false;
    }
    if (source_ && text_) {
        callback(ToUtf16(*text_));
        return true;
    }
    auto offer = offers_.find(selection_);
    if (offer == offers_.end() || !offer->second.text_) {
        callback(std::nullopt);
        return true;
    }
    Transfer transfer;
    transfer.callback_ = std::move(callback);
    return BeginRead(offer->first, offer->second.text_, std::move(transfer));
}

/**
 * @brief Queue a bounded nonblocking incoming clipboard or file transfer.
 * @param offer Native source proxy.
 * @param format Requested MIME type.
 * @param transfer Completion state to own after queuing.
 * @return True on a successfully created pipe and receive request.
 */
bool WaylandClipboard::BeginRead(wl_data_offer* offer, const char* format, Transfer transfer) {
    if (transfers_.size() >= kMaxTransfers) {
        return false;
    }
    int descriptors[2]{};
    if (!OpenPipe(descriptors)) {
        return false;
    }
    if (!MakeNonblocking(descriptors[0])) {
        close(descriptors[0]);
        close(descriptors[1]);
        return false;
    }
    transfer.deadline_ = std::chrono::steady_clock::now() + kTransferTimeout;
    transfers_.emplace(descriptors[0], std::move(transfer));
    wl_data_offer_receive(offer, format, descriptors[1]);
    close(descriptors[1]);
    return true;
}

/**
 * @brief Add active clipboard transfers to the same poll call used by the display.
 * @param descriptors Destination poll batch.
 * @param timeout Existing event loop budget.
 */
void WaylandClipboard::Prepare(std::vector<pollfd>& descriptors, std::chrono::milliseconds& timeout)
    const {
    using namespace std::chrono;
    const auto now = steady_clock::now();
    for (const auto& [fd, transfer] : transfers_) {
        descriptors.push_back({fd, static_cast<short>(transfer.outgoing_ ? POLLOUT : POLLIN), 0});
        timeout =
            std::clamp(ceil<milliseconds>(transfer.deadline_ - now), milliseconds::zero(), timeout);
    }
}

/**
 * @brief Move at most one configured chunk per ready descriptor to preserve UI fairness.
 * @param descriptors Poll result snapshot for native clipboard transfers.
 */
void WaylandClipboard::Process(std::span<const pollfd> descriptors) {
    for (const auto& descriptor : descriptors) {
        auto found = transfers_.find(descriptor.fd);
        if (found == transfers_.end()) {
            continue;
        }
        auto&      transfer = found->second;
        const auto now      = std::chrono::steady_clock::now();
        if (transfer.deadline_ <= now || (descriptor.revents & (POLLERR | POLLNVAL))) {
            Finish(descriptor.fd, false);
            continue;
        }
        if (transfer.outgoing_ && (descriptor.revents & (POLLOUT | POLLHUP))) {
            constexpr std::size_t kWriteChunk = 16384;
            const auto            remaining   = transfer.outgoing_->size() - transfer.offset_;
            const auto            count       = WritePipe(
                descriptor.fd,
                transfer.outgoing_->data() + transfer.offset_,
                std::min(remaining, kWriteChunk));
            if (count > 0) {
                transfer.offset_ += static_cast<std::size_t>(count);
                transfer.deadline_ = now + kTransferTimeout;
                if (transfer.offset_ == transfer.outgoing_->size()) {
                    Finish(descriptor.fd, true);
                }
            } else if (count == 0 || (errno != EAGAIN && errno != EINTR)) {
                Finish(descriptor.fd, false);
            }
        } else if (!transfer.outgoing_ && (descriptor.revents & (POLLIN | POLLHUP))) {
            std::array<char, 16384> bytes;
            const auto              count = read(descriptor.fd, bytes.data(), bytes.size());
            if (count > 0 && static_cast<std::size_t>(count) <=
                                 kClipboardByteLimit - transfer.incoming_.size()) {
                transfer.incoming_.append(bytes.data(), static_cast<std::size_t>(count));
                transfer.deadline_ = now + kTransferTimeout;
            } else if (count >= 0 || (errno != EAGAIN && errno != EINTR)) {
                Finish(descriptor.fd, count == 0);
            }
        }
    }
}

/**
 * @brief Subscribe to data offers for clipboard conversion.
 */
void WaylandClipboard::BindSeat() {
    if (!manager_ || !seat_ || device_) {
        return;
    }
    device_ = wl_data_device_manager_get_data_device(manager_, seat_);
    if (!device_) {
        return;
    }
    static const wl_data_device_listener kDeviceListener = [] {
        wl_data_device_listener listener{};
        listener.data_offer = [](void* data, wl_data_device*, wl_data_offer* offer) {
            auto& self = *static_cast<WaylandClipboard*>(data);
            self.offers_.try_emplace(offer);
            static const wl_data_offer_listener kOfferListener = [] {
                wl_data_offer_listener value{};
                value.offer = [](void* data, wl_data_offer* offer, const char* mime) {
                    auto& self    = *static_cast<WaylandClipboard*>(data);
                    auto& formats = self.offers_.at(offer);
                    if (std::string_view(mime) == "text/uri-list") {
                        formats.files_ = true;
                    }
                    auto& current = formats.text_;
                    for (const auto* format : kFormats) {
                        if (format == current) {
                            break;
                        }
                        if (std::string_view(mime) == format) {
                            current = format;
                            break;
                        }
                    }
                };
                value.source_actions = [](void*, wl_data_offer*, std::uint32_t) {};
                value.action         = [](void* data, wl_data_offer* offer, std::uint32_t action) {
                    static_cast<WaylandClipboard*>(data)->offers_.at(offer).action_ = action;
                };
                return value;
            }();
            wl_data_offer_add_listener(offer, &kOfferListener, data);
        };
        listener.enter = [](void* data,
                            wl_data_device*,
                            std::uint32_t  serial,
                            wl_surface*    surface,
                            wl_fixed_t     x,
                            wl_fixed_t     y,
                            wl_data_offer* offer) {
            auto& self = *static_cast<WaylandClipboard*>(data);
            self.DestroyOffer(std::exchange(self.drag_, offer));
            self.drag_window_.reset();
            self.drag_accepted_.reset();
            self.drag_serial_ = serial;
            if (surface) {
                if (auto* window = static_cast<WaylandWindow*>(wl_surface_get_user_data(surface))) {
                    self.drag_window_ = window->weak_from_this();
                }
            }
            if (offer &&
                wl_data_offer_get_version(offer) >= WL_DATA_OFFER_SET_ACTIONS_SINCE_VERSION) {
                const auto action = self.local_handler_ ? WL_DATA_DEVICE_MANAGER_DND_ACTION_MOVE
                                                        : WL_DATA_DEVICE_MANAGER_DND_ACTION_COPY;
                wl_data_offer_set_actions(offer, action, action);
            }
            self.MoveDrag(SkPoint::Make(wl_fixed_to_double(x), wl_fixed_to_double(y)));
        };
        listener.leave = [](void* data, wl_data_device*) {
            auto& self = *static_cast<WaylandClipboard*>(data);
            self.DestroyOffer(std::exchange(self.drag_, nullptr));
            self.drag_window_.reset();
            if (self.local_handler_) {
                self.local_handler_(Window::SurfaceDragPhase::PREVIEW, {}, {});
            }
        };
        listener.motion =
            [](void* data, wl_data_device*, std::uint32_t, wl_fixed_t x, wl_fixed_t y) {
                static_cast<WaylandClipboard*>(data)->MoveDrag(
                    SkPoint::Make(wl_fixed_to_double(x), wl_fixed_to_double(y)));
            };
        listener.drop = [](void* data, wl_data_device*) {
            static_cast<WaylandClipboard*>(data)->DropFiles();
        };
        listener.selection = [](void* data, wl_data_device*, wl_data_offer* offer) {
            auto& self = *static_cast<WaylandClipboard*>(data);
            if (offer != self.selection_) {
                self.DestroyOffer(std::exchange(self.selection_, offer));
            }
        };
        return listener;
    }();
    wl_data_device_add_listener(device_, &kDeviceListener, this);
}

/**
 * @brief Report changes in MIME acceptance while the compositor moves the drag cursor.
 * @param position Window client coordinates, already in logical surface units.
 */
void WaylandClipboard::MoveDrag(SkPoint position) {
    drag_point_ = position;
    if (local_handler_ && drag_) {
        if (!drag_accepted_) {
            wl_data_offer_accept(drag_, drag_serial_, "application/x-xos-local-drag");
            drag_accepted_ = true;
        }
        local_handler_(Window::SurfaceDragPhase::PREVIEW, drag_window_, position);
        return;
    }
    if (!drag_) {
        return;
    }
    const auto window = drag_window_.lock();
    const auto found  = offers_.find(drag_);
    const bool accepts =
        found != offers_.end() && found->second.files_ && window && window->CanDropFiles(position);
    if (drag_accepted_ != accepts) {
        wl_data_offer_accept(drag_, drag_serial_, accepts ? "text/uri-list" : nullptr);
        drag_accepted_ = accepts;
    }
}

/**
 * @brief Retain an accepted drag offer until the file list pipe completes.
 */
void WaylandClipboard::DropFiles() {
    auto*      offer = std::exchange(drag_, nullptr);
    const auto found = offers_.find(offer);

    /*
     * The payload stays in process. Only acknowledge a negotiated move.
     * The source's drop_performed event completes the client transaction.
     */
    if (local_source_ && found != offers_.end() &&
        found->second.action_ == WL_DATA_DEVICE_MANAGER_DND_ACTION_MOVE) {
        wl_data_offer_finish(offer);
        DestroyOffer(offer);
        return;
    }
    const auto window = drag_window_.lock();
    if (found == offers_.end() || !window || drag_accepted_ != true ||
        !window->CanDropFiles(drag_point_) ||
        (wl_data_offer_get_version(offer) >= WL_DATA_OFFER_FINISH_SINCE_VERSION &&
         found->second.action_ != WL_DATA_DEVICE_MANAGER_DND_ACTION_COPY)) {
        DestroyOffer(offer);
        return;
    }
    Transfer transfer;
    transfer.drop_        = offer;
    transfer.drop_window_ = window;
    transfer.drop_point_  = drag_point_;
    if (!BeginRead(offer, "text/uri-list", std::move(transfer))) {
        DestroyOffer(offer);
    }
}

/**
 * @brief Clear clipboard state before notifying pending readers of seat loss.
 * @param notify True when the UI event loop is still active.
 */
void WaylandClipboard::Reset(bool notify) {
    /*
     * Seat teardown can precede the terminal event. The protocol prohibits
     * a wire destroy request on a still-active drag role.
     */
    if (drag_role_) {
        wl_proxy_destroy(std::exchange(drag_role_, nullptr));
    }
    if (local_source_) {
        wl_data_source_destroy(std::exchange(local_source_, nullptr));
    }
    auto handler = std::exchange(local_handler_, {});
    if (notify && handler) {
        handler(Window::SurfaceDragPhase::CANCEL, {}, {});
    }
    auto transfers = std::move(transfers_);
    for (const auto& [fd, unused] : transfers) {
        static_cast<void>(unused);
        close(fd);
    }
    for (const auto& [offer, unused] : offers_) {
        static_cast<void>(unused);
        wl_data_offer_destroy(offer);
    }
    offers_.clear();
    drag_ = nullptr;
    drag_window_.reset();
    drag_accepted_.reset();
    selection_ = nullptr;
    if (source_) {
        wl_data_source_destroy(std::exchange(source_, nullptr));
    }
    if (device_) {
        if (wl_data_device_get_version(device_) >= WL_DATA_DEVICE_RELEASE_SINCE_VERSION) {
            wl_data_device_release(device_);
        } else {
            wl_data_device_destroy(device_);
        }
        device_ = nullptr;
    }
    text_.reset();
    serial_ = 0;
    if (notify) {
        for (auto& [fd, transfer] : transfers) {
            static_cast<void>(fd);
            if (transfer.callback_) {
                transfer.callback_(std::nullopt);
            }
        }
    }
}

/**
 * @brief Remove ownership of a protocol offer while allowing an already-open pipe to drain.
 * @param offer Native offer to destroy, if present.
 */
void WaylandClipboard::DestroyOffer(wl_data_offer* offer) noexcept {
    if (offer && offers_.erase(offer)) {
        wl_data_offer_destroy(offer);
    }
}

/**
 * @brief Release a transfer before executing its result callback.
 * @param descriptor Native clipboard pipe.
 * @param success Whether the complete payload reached the receiver.
 */
void WaylandClipboard::Finish(int descriptor, bool success) {
    auto node = transfers_.extract(descriptor);
    close(descriptor);
    auto& transfer = node.mapped();
    if (auto* offer = transfer.drop_) {
        const auto window   = transfer.drop_window_.lock();
        bool       accepted = false;
        if (success && window && window->CanDropFiles(transfer.drop_point_)) {
            try {
                accepted = window->DispatchFileDrop(
                    {transfer.drop_point_, ParseFileUriList(transfer.incoming_)});
            } catch (...) {
                accepted = false;
            }
        }
        if (offers_.contains(offer) && accepted &&
            wl_data_offer_get_version(offer) >= WL_DATA_OFFER_FINISH_SINCE_VERSION) {
            wl_data_offer_finish(offer);
        }
        DestroyOffer(offer);
    }
    if (transfer.callback_) {
        std::optional<std::u16string> value;
        if (success) {
            auto decoded = ToUtf16(transfer.incoming_);
            if (transfer.incoming_.empty() || !decoded.empty()) {
                value = std::move(decoded);
            }
        }
        transfer.callback_(std::move(value));
    }
}

}
