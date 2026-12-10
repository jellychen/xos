/**
 * @file media-muxer.cc
 * @brief Implements single-file, bounded memory, and positional callback output.
 */

#include "media-muxer.h"

#include <algorithm>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <system_error>
#include <utility>

namespace XOS::Detail {
namespace {

/**
 * @brief Convert a portable path to the UTF-8 spelling expected by FFmpeg.
 * @param path Filesystem path.
 * @return UTF-8 path.
 */
std::string PathString(const std::filesystem::path& path) {
    const auto name = path.u8string();
    return std::string(name.begin(), name.end());
}

/**
 * @brief Prevent a muxer from opening a secondary output or protocol.
 * @param format Requesting context.
 * @param io Requested output handle.
 * @param url Requested name.
 * @param flags Open flags.
 * @param options Open options.
 * @return FFmpeg permission failure.
 */
int DenyAuxiliaryOutput(
    AVFormatContext* format,
    AVIOContext**    io,
    const char*      url,
    int              flags,
    AVDictionary**   options) noexcept {
    (void)format;
    (void)io;
    (void)url;
    (void)flags;
    (void)options;
    return AVERROR(EACCES);
}

}  // namespace

/**
 * @brief Configure a file destination without touching its final path.
 * @param path Final output path.
 * @param format Requested or inferred muxer name.
 */
MediaMuxer::MediaMuxer(const std::filesystem::path& path, const std::string& format)
    : destination_(std::filesystem::absolute(path)) {
    Open(format, PathString(destination_.filename()));
}

/**
 * @brief Configure a bounded in-memory destination.
 * @param bytes Vector to replace after successful finalization.
 * @param format Requested muxer name.
 * @param limit Byte limit for the staged output.
 */
MediaMuxer::MediaMuxer(std::vector<std::byte>& bytes, const std::string& format, std::size_t limit)
    : result_(&bytes) {
    if (limit == 0 || limit > bytes_.max_size() || !std::in_range<std::int64_t>(limit)) {
        throw std::invalid_argument("Invalid media size limit");
    }
    limit_ = static_cast<std::int64_t>(limit);
    Open(format, {});
}

/**
 * @brief Configure caller-managed seekable output.
 * @param write Callback to store an entire block at its byte offset.
 * @param format Requested muxer name.
 */
MediaMuxer::MediaMuxer(AudioWriteBytes write, const std::string& format)
    : write_(std::move(write)) {
    if (!write_) {
        throw std::invalid_argument("Media write callback is empty");
    }
    Open(format, {});
}

/**
 * @brief Close any open AVIO before releasing its context and staging storage.
 */
MediaMuxer::~MediaMuxer() {
    if (io_) {
        av_freep(&io_->buffer);
        avio_context_free(&io_);
        format_->pb = nullptr;
    }
}

/**
 * @brief Select a container that uses one caller-controlled destination.
 * @param format Requested name.
 * @param filename Filename for format inference.
 */
void MediaMuxer::Open(const std::string& format, const std::string& filename) {
    if (format.empty() && filename.empty()) {
        throw std::invalid_argument("Media output requires a container name");
    }
    auto*      context = static_cast<AVFormatContext*>(nullptr);
    const auto status  = avformat_alloc_output_context2(
        &context,
        nullptr,
        format.empty() ? nullptr : format.c_str(),
        filename.empty() ? nullptr : filename.c_str());
    format_.reset(context);
    CheckAudioStatus(status, "Select media container");
    if ((context->oformat->flags & AVFMT_NOFILE) != 0) {
        throw std::invalid_argument("Media output requires a single-destination container");
    }
    context->io_open = DenyAuxiliaryOutput;
}

/**
 * @brief Get the context shared with the encoder or packet copier.
 * @return Borrowed FFmpeg output format context.
 */
AVFormatContext* MediaMuxer::Format() const noexcept {
    return format_.get();
}

/**
 * @brief Open staging or custom output and serialize the header.
 */
void MediaMuxer::WriteHeader() {
    if (!destination_.empty()) {
        auto staging = XOS::Common::TemporaryDirectory::Create(destination_.parent_path());
        if (!staging) {
            throw std::system_error(staging.GetError(), "Stage media output");
        }
        staging_.emplace(std::move(staging).GetValue());
        temporary_ = staging_->Path() / "media";
        auto file  = Common::File::Open(
            temporary_,
            {.access_      = Common::FileAccess::WRITE,
              .disposition_ = Common::FileDisposition::CREATE_EXCLUSIVE});
        if (!file) {
            throw std::system_error(file.GetError(), "Open staged media output file");
        }
        file_ = std::move(file).GetValue();
    }

    // All destinations use positional I/O, including with FFmpeg builds that omit file protocols.
    constexpr int kBufferBytes = 16 * 1024;
    auto*         buffer       = static_cast<std::uint8_t*>(av_malloc(kBufferBytes));
    if (!buffer) {
        throw std::bad_alloc();
    }
    io_ = avio_alloc_context(buffer, kBufferBytes, 1, this, nullptr, WriteBytes, SeekBytes);
    if (!io_) {
        av_free(buffer);
        throw std::bad_alloc();
    }
    format_->pb = io_;
    format_->flags |= AVFMT_FLAG_CUSTOM_IO;
    Check(avformat_write_header(format_.get(), nullptr), "Write media container header");
    Check(format_->pb->error, "Write media output");
}

/**
 * @brief Interleave an encoded packet and check both muxer and destination.
 * @param packet Owned packet reference transferred to FFmpeg.
 */
void MediaMuxer::WritePacket(AVPacket* packet) {
    Check(av_interleaved_write_frame(format_.get(), packet), "Write encoded media packet");
    Check(format_->pb->error, "Write media output");
}

/**
 * @brief Finish the container and publish only after the output has been flushed.
 * @param stop Optional cancellation signal.
 */
void MediaMuxer::Finish(Net::StopToken stop) {
    if (stop.stop_requested()) {
        CheckAudioStatus(AVERROR_EXIT, "Finish media output");
    }
    Check(av_write_trailer(format_.get()), "Write media container trailer");
    avio_flush(format_->pb);
    Check(format_->pb->error, "Flush media output");
    if (const auto error = file_.Close()) {
        throw std::system_error(error, "Close media output file");
    }
    if (stop.stop_requested()) {
        CheckAudioStatus(AVERROR_EXIT, "Publish media output");
    }
    if (!destination_.empty()) {
        std::filesystem::rename(temporary_, destination_);
    } else if (result_) {
        *result_ = std::move(bytes_);
    }
}

/**
 * @brief Propagate callback failures with their original C++ exception.
 * @param status FFmpeg operation status.
 * @param operation Description used for other failures.
 */
void MediaMuxer::Check(int status, const char* operation) const {
    if (write_error_) {
        std::rethrow_exception(write_error_);
    }
    CheckAudioStatus(status, operation);
}

/**
 * @brief Store a buffered data block at the current output position.
 * @param opaque Muxer instance.
 * @param data Output bytes borrowed for this call.
 * @param count Requested write size.
 * @return Written count or FFmpeg error.
 */
int MediaMuxer::WriteBytes(
    void* opaque,
#if FF_API_AVIO_WRITE_NONCONST
    std::uint8_t* data,
#else
    const std::uint8_t* data,
#endif
    int count) noexcept {
    auto& muxer = *static_cast<MediaMuxer*>(opaque);
    if (muxer.write_error_) {
        return AVERROR(EIO);
    }
    if (count < 0 || count > muxer.limit_ - muxer.cursor_) {
        return AVERROR(ENOSPC);
    }
    if (count == 0) {
        return 0;
    }
    try {
        const auto end   = muxer.cursor_ + count;
        const auto block = std::span(data, static_cast<std::size_t>(count));
        if (muxer.result_) {
            const auto size   = static_cast<std::size_t>(end);
            auto&      buffer = muxer.bytes_;
            if (size > buffer.capacity()) {
                // Grow geometrically without letting vector growth exceed the configured limit.
                const auto limit  = static_cast<std::size_t>(muxer.limit_);
                const auto growth = std::min(buffer.capacity(), limit - buffer.capacity());
                buffer.reserve(std::max(size, buffer.capacity() + growth));
            }
            if (end > muxer.length_) {
                buffer.resize(size);
            }
            std::memcpy(buffer.data() + muxer.cursor_, block.data(), block.size());
        } else if (muxer.file_) {
            const auto result = muxer.file_.WriteAtBestEffort(muxer.cursor_, block);
            if (result.error_) {
                throw std::system_error(result.error_, "Write media output file");
            }
        } else {
            muxer.write_(static_cast<std::uint64_t>(muxer.cursor_), std::as_bytes(block));
        }
        muxer.cursor_ = end;
        muxer.length_ = std::max(muxer.length_, end);
        return count;
    } catch (...) {
        muxer.write_error_ = std::current_exception();
        return AVERROR(EIO);
    }
}

/**
 * @brief Keep custom output seeks bounded by the destination limit.
 * @param opaque Muxer instance.
 * @param offset Byte displacement.
 * @param origin Seek origin and flags.
 * @return Requested position, size, or FFmpeg error.
 */
std::int64_t MediaMuxer::SeekBytes(void* opaque, std::int64_t offset, int origin) noexcept {
    auto&        muxer = *static_cast<MediaMuxer*>(opaque);
    std::int64_t base  = 0;
    switch (origin & ~AVSEEK_FORCE) {
    case AVSEEK_SIZE: return muxer.length_;
    case SEEK_SET:    break;
    case SEEK_CUR:    base = muxer.cursor_; break;
    case SEEK_END:    base = muxer.length_; break;
    default:          return AVERROR(EINVAL);
    }
    if (offset < -base || offset > muxer.limit_ - base) {
        return AVERROR(EINVAL);
    }
    muxer.cursor_ = base + offset;
    return muxer.cursor_;
}

}  // namespace XOS::Detail
