/**
 * @file media-input.cc
 * @brief Implements seekable single-file demuxing with cancellation.
 */

#include "media-input.h"
#include "operation.h"
#include "../audio/http-audio-source.h"
#include <net/protocol/http/downloader.h>
#include <cstring>

#include <algorithm>
#include <cstdio>
#include <limits>
#include <utility>

namespace XOS::AV::Detail {
namespace {

/**
 * @brief Forbid nested inputs such as external playlist segments.
 * @return FFmpeg permission failure.
 */
int DenyNestedInput(AVFormatContext*, AVIOContext**, const char*, int, AVDictionary**) noexcept {
    return AVERROR(EACCES);
}

/**
 * @brief Close a demuxer and the custom I/O buffer it borrowed.
 * @param format Owned format context or null.
 * @param io Owned custom I/O context or null.
 */
void FreeDemuxer(AVFormatContext* format, AVIOContext* io) noexcept {
    avformat_close_input(&format);
    if (io) {
        av_freep(&io->buffer);
        avio_context_free(&io);
    }
}

}  // namespace

/**
 * @brief Open a local file and probe its independently stored tracks.
 * @param path Source file path.
 * @param stop Lifetime cancellation signal.
 * @param operation Optional cancellation for this open operation.
 */
MediaInput::MediaInput(
    const std::filesystem::path& path,
    Common::StopToken            stop,
    Common::StopToken            operation)
    : MediaInput(MediaSource::File(path), stop, operation) {
}

/**
 * @brief Resolve the source backing store and probe it through FFmpeg's custom I/O.
 * @param source File, memory buffer or HTTP(S) location.
 * @param stop Lifetime cancellation.
 * @param operation Cancellation for this probe.
 * @param waiting Optional observer for range misses and retries.
 */
MediaInput::MediaInput(
    const MediaSource&        source,
    Common::StopToken         stop,
    Common::StopToken         operation,
    std::function<void(bool)> waiting)
    : stop_(std::move(stop)), operation_(std::move(operation)) {
    CheckCancellation();
    if (const auto* path = std::get_if<std::filesystem::path>(&source.Get())) {
        if (path->empty()) {
            throw Error{Error::Code::INVALID_ARGUMENT, "A media source path is required"};
        }
        filename_ = path->filename().u8string();
        auto file = Common::File::Open(*path);
        if (!file) {
            throw Error{Error::Code::FILE_IO, "Open media source: " + file.GetError().message()};
        }
        file_           = std::move(file).GetValue();
        const auto size = file_.GetLength();
        if (!size) {
            throw Error{
                Error::Code::FILE_IO, "Read media source length: " + size.GetError().message()};
        }
        length_ = size.GetValue();
    } else if (const auto* memory = std::get_if<MediaSource::SharedBytes>(&source.Get())) {
        if (!*memory || (*memory)->empty() || !std::in_range<std::int64_t>((*memory)->size())) {
            throw Error{
                Error::Code::INVALID_ARGUMENT, "Encoded video memory is empty or too large"};
        }
        bytes_  = *memory;
        length_ = static_cast<std::int64_t>(bytes_->size());
    } else {
        const auto& url = std::get<std::string>(source.Get());
        if ((!url.starts_with("http://") && !url.starts_with("https://")) ||
            url.find_first_of("\r\n\t") != std::string::npos ||
            url.find('\0') != std::string::npos) {
            throw Error{Error::Code::INVALID_ARGUMENT, "An absolute HTTP(S) video URL is required"};
        }
        const auto timeout = source.RequestTimeout();
        if (timeout && *timeout <= std::chrono::milliseconds::zero()) {
            throw Error{Error::Code::INVALID_ARGUMENT, "The HTTP media timeout must be positive"};
        }
        auto network = Run(Error::Code::NETWORK, [&] {
            Common::StopSource requestStop;
            const auto         cancel = [&] { requestStop.request_stop(); };
            const Common::StopCallback<decltype(cancel)> lifetime(stop_, cancel);
            const Common::StopCallback<decltype(cancel)> operationStop(operation_, cancel);
            auto downloader = std::make_shared<Net::HttpDownloader>();
            return std::make_unique<XOS::Detail::HttpAudioSource>(
                [downloader = std::move(downloader)](
                    std::string_view address, const Net::RequestOptions& settings) {
                    return downloader->DownloadToMemory(address, settings);
                },
                url,
                Net::RequestOptions{.timeout_ = timeout, .stop_token_ = requestStop.get_token()},
                true,
                std::move(waiting));
        });
        CheckCancellation();
        if (!network) {
            throw std::move(network).GetError();
        }
        remote_ = std::move(network).GetValue();
        length_ = remote_->Size();
    }
    Open();
}

/**
 * @brief Probe the already opened file using its custom positional I/O.
 */
void MediaInput::Open() {
    read_error_ = {};
    try {
        constexpr int kIoBuffer = 32 * 1024;  // Bytes staged by FFmpeg per read.
        auto*         buffer    = static_cast<std::uint8_t*>(av_malloc(kIoBuffer));
        if (!buffer) {
            throw std::bad_alloc();
        }
        io_ = avio_alloc_context(buffer, kIoBuffer, 0, this, ReadBytes, nullptr, SeekBytes);
        if (!io_) {
            av_free(buffer);
            throw std::bad_alloc();
        }
        format_ = avformat_alloc_context();
        if (!format_) {
            throw std::bad_alloc();
        }
        format_->pb = io_;
        format_->flags |= AVFMT_FLAG_CUSTOM_IO;
        format_->io_open            = DenyNestedInput;
        format_->interrupt_callback = {
            [](void* input) {
                return static_cast<int>(static_cast<MediaInput*>(input)->IsCancelled());
            },
            this};
        const auto opened = avformat_open_input(
            &format_, reinterpret_cast<const char*>(filename_.c_str()), nullptr, nullptr);
        CheckCancellation();
        CheckInput(opened, "Open media container", Error::Code::PARSE);
        const auto probed = avformat_find_stream_info(format_, nullptr);
        CheckCancellation();
        CheckInput(probed, "Probe media tracks", Error::Code::PARSE);
    } catch (...) {
        Close();
        throw;
    }
}

/**
 * @brief Release the demuxer before its custom I/O.
 */
MediaInput::~MediaInput() {
    Close();
}

/**
 * @brief Release FFmpeg resources in borrowing order.
 */
void MediaInput::Close() noexcept {
    FreeDemuxer(std::exchange(format_, nullptr), std::exchange(io_, nullptr));
}

/**
 * @brief Restore byte-zero demuxing without reopening a different file at the same path.
 */
void MediaInput::Restart() {
    CheckCancellation();
    auto*      previous       = std::exchange(format_, nullptr);
    auto*      previousIo     = std::exchange(io_, nullptr);
    const auto previousCursor = std::exchange(cursor_, 0);
    try {
        Open();
    } catch (...) {
        format_ = previous;
        io_     = previousIo;
        cursor_ = previousCursor;
        throw;
    }
    FreeDemuxer(previous, previousIo);
}

/**
 * @brief Install cancellation for the next operation on the owner thread.
 * @param stop Additional cancellation that leaves lifetime cancellation intact.
 */
void MediaInput::SetOperationStop(Common::StopToken stop, bool transfersOnly) noexcept {
    operation_ = std::move(stop);
    transfers_only_ = transfersOnly;
}

/**
 * @brief Check both cancellation sources for the FFmpeg interruption callback.
 * @return True if the operation should stop.
 */
bool MediaInput::IsCancelled() const noexcept {
    return stop_.stop_requested() || (!transfers_only_ && operation_.stop_requested());
}

/**
 * @brief Convert a cancellation request to a typed failure.
 */
void MediaInput::CheckCancellation() const {
    CheckStop(stop_);
    if (!transfers_only_) {
        CheckStop(operation_);
    }
}

/**
 * @brief Inspect the opened container.
 * @return Borrowed demuxer.
 */
AVFormatContext* MediaInput::Format() const noexcept {
    return format_;
}

/**
 * @brief Find a selectable video or audio track.
 * @param type Requested media type.
 * @param track Optional absolute stream index.
 * @return Borrowed stream or null if no default exists.
 */
AVStream* MediaInput::Find(AVMediaType type, std::optional<int> track) const {
    if (track && (*track < 0 || static_cast<unsigned>(*track) >= format_->nb_streams)) {
        throw Error{Error::Code::NO_TRACK, "Media track index is out of range"};
    }
    const auto index = track.value_or(av_find_best_stream(format_, type, -1, -1, nullptr, 0));
    if (index < 0) {
        return nullptr;
    }
    auto* stream = format_->streams[index];
    if (stream->codecpar->codec_type != type ||
        (stream->disposition & AV_DISPOSITION_ATTACHED_PIC) != 0) {
        if (track) {
            throw Error{Error::Code::NO_TRACK, "Media track has the wrong type"};
        }
        // Some audio containers advertise cover art as video.
        for (unsigned i = 0; i < format_->nb_streams; ++i) {
            auto* candidate = format_->streams[i];
            if (candidate->codecpar->codec_type == type &&
                !(candidate->disposition & AV_DISPOSITION_ATTACHED_PIC)) {
                return candidate;
            }
        }
        return nullptr;
    }
    return stream;
}

/**
 * @brief Get the position at which a stream begins.
 * @param stream A track from this demuxer.
 * @return Time relative to the container start.
 */
MediaTime MediaInput::Start(const AVStream& stream) const noexcept {
    return stream.start_time == AV_NOPTS_VALUE ? MediaTime{} : ToTime(stream, stream.start_time);
}

/**
 * @brief Read and verify one demuxed packet.
 * @param packet Destination packet.
 * @return False at EOF.
 */
bool MediaInput::Read(AVPacket* packet) {
    CheckCancellation();
    read_error_       = {};
    const auto status = av_read_frame(format_, packet);
    CheckCancellation();
    CheckInput(status == AVERROR_EOF ? 0 : status, "Read media packet", Error::Code::PARSE);
    if (status == AVERROR_EOF) {
        return false;
    }
    return true;
}

/**
 * @brief Reposition using the selected stream's keyframe index.
 * @param stream Track used to index the seek.
 * @param time Container-relative target.
 */
void MediaInput::Seek(const AVStream& stream, MediaTime time) {
    const auto origin = format_->start_time == AV_NOPTS_VALUE ? 0 : format_->start_time;
    const auto target = av_sat_add64(origin, std::max(Start(stream), time).count());
    const auto ticks  = av_rescale_q_rnd(target, kMediaTimeBase, stream.time_base, AV_ROUND_DOWN);
    read_error_       = {};
    const auto status = av_seek_frame(format_, stream.index, ticks, AVSEEK_FLAG_BACKWARD);
    CheckCancellation();
    CheckInput(status, "Seek media source", Error::Code::INPUT);
}

/** @brief Return the demuxer key timestamp in the same time base as the seek cursor. */
std::optional<MediaTime> MediaInput::KeyframeAtOrBefore(AVStream& stream, MediaTime time)
    const noexcept {
    const auto  origin = format_->start_time == AV_NOPTS_VALUE ? 0 : format_->start_time;
    const auto  target = av_sat_add64(origin, time.count());
    const auto  ticks  = av_rescale_q_rnd(target, kMediaTimeBase, stream.time_base, AV_ROUND_DOWN);
    const auto* key = avformat_index_get_entry_from_timestamp(&stream, ticks, AVSEEK_FLAG_BACKWARD);
    if (!key || !(key->flags & AVINDEX_KEYFRAME) || key->timestamp == AV_NOPTS_VALUE) {
        return std::nullopt;
    }
    return ToTime(stream, key->timestamp);
}

/**
 * @brief Convert native ticks to signed microseconds relative to the source origin.
 * @param stream Track defining the time base.
 * @param ticks Native presentation time.
 * @return Container-relative time.
 */
MediaTime MediaInput::ToTime(const AVStream& stream, std::int64_t ticks) const noexcept {
    const auto origin = format_->start_time == AV_NOPTS_VALUE ? 0 : format_->start_time;
    return MediaTime(av_sat_sub64(av_rescale_q(ticks, stream.time_base, kMediaTimeBase), origin));
}

/**
 * @brief Serve bytes from the source at FFmpeg's current offset.
 * @param opaque Media input owning the file.
 * @param data Buffer owned by FFmpeg.
 * @param count Maximum requested bytes.
 * @return Bytes read or an FFmpeg failure code.
 */
int MediaInput::ReadBytes(void* opaque, std::uint8_t* data, int count) noexcept {
    auto& input = *static_cast<MediaInput*>(opaque);
    if (input.IsCancelled()) {
        return AVERROR_EXIT;
    }
    try {
        const auto bytes =
            static_cast<int>(input.ReadSource({data, static_cast<std::size_t>(count)}));
        input.cursor_ += bytes;
        return bytes == 0 ? AVERROR_EOF : bytes;
    } catch (...) {
        input.read_error_ = std::current_exception();
        return input.IsCancelled() ? AVERROR_EXIT : AVERROR(EIO);
    }
}

/**
 * @brief Preserve a byte-source error through the demuxer's C callback.
 * @param status Result from FFmpeg.
 * @param operation Description of the demuxer operation.
 */
void MediaInput::CheckInput(int status, const char* operation, Error::Code code) {
    if (auto error = std::exchange(read_error_, {})) {
        // A cancelled range may be surfaced as a short packet by the demuxer. Always reject
        // it before decoding and preserve cancellation instead of reporting a parse failure.
        CheckStop(operation_);
        auto result = Run(remote_ ? Error::Code::NETWORK : Error::Code::FILE_IO, [&] {
            std::rethrow_exception(error);
        });
        throw std::move(result).GetError();
    }
    Check(status, code, operation);
}

/**
 * @brief Read one I/O window without copying the entire encoded source.
 * @param target Destination provided by FFmpeg.
 * @return Number of source bytes read.
 */
std::size_t MediaInput::ReadSource(std::span<std::uint8_t> target) {
    if (cursor_ >= length_) {
        return 0;
    }
    if (bytes_) {
        const auto count = std::min<std::uint64_t>(target.size(), length_ - cursor_);
        std::memcpy(target.data(), bytes_->data() + cursor_, static_cast<std::size_t>(count));
        return static_cast<std::size_t>(count);
    }
    if (remote_) {
        if (stop_.stop_possible() && operation_.stop_possible()) {
            Common::StopSource requestStop;
            const auto         cancel = [&] { requestStop.request_stop(); };
            const Common::StopCallback<decltype(cancel)> lifetime(stop_, cancel);
            const Common::StopCallback<decltype(cancel)> operationStop(operation_, cancel);
            remote_->SetReadStop(requestStop.get_token());
            return remote_->Read(cursor_, std::as_writable_bytes(target));
        }
        remote_->SetReadStop(operation_.stop_possible() ? operation_ : stop_);
        return remote_->Read(cursor_, std::as_writable_bytes(target));
    }
    auto read = file_.ReadAt(cursor_, target);
    if (!read) {
        throw Error{Error::Code::FILE_IO, "Read media source: " + read.GetError().message()};
    }
    return read.GetValue();
}

/**
 * @brief Update the file cursor without modifying the underlying file handle.
 * @param opaque Media input owning the cursor.
 * @param offset Signed offset in bytes.
 * @param origin FFmpeg seek origin.
 * @return New position or an FFmpeg failure code.
 */
std::int64_t MediaInput::SeekBytes(void* opaque, std::int64_t offset, int origin) noexcept {
    auto&        input = *static_cast<MediaInput*>(opaque);
    std::int64_t base  = 0;  // Absolute byte offset for the requested origin.
    switch (origin & ~AVSEEK_FORCE) {
    case AVSEEK_SIZE: return input.length_;
    case SEEK_SET:    break;
    case SEEK_CUR:    base = input.cursor_; break;
    case SEEK_END:    base = input.length_; break;
    default:          return AVERROR(EINVAL);
    }
    if (offset < -base || offset > std::numeric_limits<std::int64_t>::max() - base) {
        return AVERROR(EINVAL);
    }
    input.cursor_ = base + offset;
    return input.cursor_;
}

/**
 * @brief Inspect a stream duration without assuming the container length.
 * @param stream Track carrying the duration.
 * @return A positive duration when advertised.
 */
std::optional<MediaTime> TrackDuration(const AVStream& stream) noexcept {
    if (stream.duration <= 0) {
        return std::nullopt;
    }
    return MediaTime(av_rescale_q(stream.duration, stream.time_base, kMediaTimeBase));
}

}  // namespace XOS::AV::Detail
