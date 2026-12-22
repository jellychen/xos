/**
 * @file torrent-tests.cc
 * @brief Exercises the public BitTorrent API against an isolated local swarm.
 */

#include <torrent/torrent.h>

#include <array>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <optional>
#include <random>
#include <stdexcept>
#include <string>
#include <system_error>
#include <thread>

#include "../../components/torrent/digest.h"

namespace {

namespace fs = std::filesystem;
using namespace XOS::Torrent;
using namespace std::chrono_literals;

/**
 * @brief Provides a temporary directory for one independent swarm.
 */
class Workspace {
public:

    /**
     * @brief Creates a unique directory under the operating system's temporary directory.
     */
    Workspace()
        : path_(
              fs::temp_directory_path() /
              ("xos-torrent-" + std::to_string(std::random_device{}()))) {
        if (!fs::create_directory(path_)) {
            throw std::runtime_error("Cannot create a unique torrent test directory");
        }
    }

    /**
     * @brief Removes the fixture after the seeder and downloaders have stopped.
     */
    ~Workspace() {
        std::error_code error;
        fs::remove_all(path_, error);
    }

    /**
     * @brief Root for test metadata, source payload, and downloads.
     */
    const fs::path path_;
};

/**
 * @brief Checks a test condition in both debug and release builds.
 * @param condition Expected property.
 * @param message Failure to report.
 */
void Require(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

/**
 * @brief Writes a fixture file and verifies that the whole payload was accepted.
 * @param path File to create or replace.
 * @param contents Binary contents.
 */
void Write(const fs::path& path, std::span<const char> contents) {
    std::ofstream file(path, std::ios::binary);
    file.write(contents.data(), static_cast<std::streamsize>(contents.size()));
    file.close();
    Require(file.good(), "Could not write torrent fixture");
}

/**
 * @brief Reads a completed disk file for comparison.
 * @param path Payload file to verify.
 * @return Its bytes.
 */
std::string Read(const fs::path& path) {
    std::ifstream file(path, std::ios::binary);
    Require(file.good(), "Could not read the downloaded payload");
    return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
}

/**
 * @brief Creates network settings for an isolated loopback swarm.
 * @return Settings without DHT, multicast discovery, or router mapping.
 */
Settings LocalSettings() {
    return {
        .listen_ = {"127.0.0.1", 0},
          .enable_trackers_ = false, .enable_dht_ = false
    };
}

/**
 * @brief Checks that a transfer wait reports cancellation through its standard error code.
 * @param transfer Canceled transfer.
 */
void ExpectCanceled(const Transfer& transfer) {
    try {
        Require(transfer.WaitFor(5s), "Cancellation did not wake a waiting handle");
    } catch (const std::system_error& error) {
        Require(error.code() == std::errc::operation_canceled, "Unexpected cancellation error");
        const auto progress = transfer.GetProgress();
        Require(progress.IsDone() && progress.phase_ == Phase::CANCELED, "Missing canceled phase");
        Require(progress.error_code_ == std::errc::operation_canceled, "Missing cancellation code");
        Require(transfer.GetOutputPath().empty(), "Canceled download exposed an output path");
        return;
    }
    throw std::runtime_error("Canceled torrent completed successfully");
}

/**
 * @brief Checks that a failed job wakes waiters and records an error.
 * @param transfer Transfer submitted with an invalid source or destination.
 * @param expected Standard error code expected by the caller.
 */
void ExpectFailed(const Transfer& transfer, std::errc expected) {
    try {
        if (!transfer.WaitFor(5s)) {
            throw std::runtime_error("Failed torrent did not wake a waiting handle");
        }
    } catch (const std::system_error& error) {
        Require(error.code() == expected, "Unexpected torrent error code");
        const auto progress = transfer.GetProgress();
        Require(
            progress.IsDone() && progress.phase_ == Phase::FAILED &&
                progress.error_code_ == expected && !progress.error_.empty(),
            "Missing failed phase or diagnostic");
        Require(transfer.GetOutputPath().empty(), "Failed download exposed an output path");
        return;
    }
    throw std::runtime_error("Invalid torrent completed successfully");
}

/**
 * @brief Checks verified multi-file transfers through both public entry points.
 * @param root Temporary directory for the swarm.
 */
void TestTransfers(const fs::path& root) {
    // Cross a file boundary in a piece and leave a short final block.
    std::string  payload(768 * 1024 + 137, '\0');
    std::mt19937 random(42);
    for (auto& byte : payload) {
        byte = static_cast<char>(random() & 0xff);
    }
    const std::string tail     = "second payload file\n";
    const fs::path    seedRoot = root / "seed";
    fs::create_directories(seedRoot / "payload");
    Write(seedRoot / "payload/content.bin", payload);
    Write(seedRoot / "payload/tail.txt", tail);

    const auto            stream = payload + std::string(11, '\0') + tail;
    std::string           hashes;
    constexpr std::size_t kPieceSize = 16 * 1024;
    for (std::size_t offset = 0; offset < stream.size(); offset += kPieceSize) {
        const auto digest = Detail::Sha1(std::string_view(stream).substr(offset, kPieceSize));
        hashes.append(digest.data(), digest.size());
    }
    const auto info = "d5:filesld6:lengthi" + std::to_string(payload.size()) +
                      "e4:pathl11:content.bineed4:attr1:p6:lengthi11e4:pathl7:paddingeed6:lengthi" +
                      std::to_string(tail.size()) +
                      "e4:pathl8:tail.txteee4:name7:payload12:piece lengthi16384e6:pieces" +
                      std::to_string(hashes.size()) + ":" + hashes + 'e';
    const auto metadata    = "d4:info" + info + 'e';
    const auto torrentPath = root / fs::path(u8"种子.torrent");
    Write(torrentPath, metadata);

    const auto source = Source::FromFile(torrentPath);
    Client     seeder(LocalSettings());
    const auto seed = seeder.DownloadAsync(source, seedRoot);
    Require(seed.WaitFor(15s), "Existing payload did not enter seeding");
    Client competingClient(LocalSettings());
    ExpectFailed(
        competingClient.DownloadAsync(source, seedRoot), std::errc::device_or_resource_busy);

    const auto linked = root / "linked";
    fs::create_directories(linked);
    std::error_code linkError;
    fs::create_directory_symlink(seedRoot / "payload", linked / "payload", linkError);
    // Creating symbolic links can require an OS privilege, especially on Windows.
    if (!linkError) {
        ExpectFailed(competingClient.DownloadAsync(source, linked), std::errc::permission_denied);
    }
    const std::array peers = {
        Peer{"127.0.0.1", seeder.ListenPort()}
    };

    // Damage one piece after the peer verified its seed. The downloader should retry it elsewhere.
    const auto damagedRoot = root / "damaged-seed";
    fs::create_directories(damagedRoot / "payload");
    Write(damagedRoot / "payload/content.bin", payload);
    Write(damagedRoot / "payload/tail.txt", tail);
    Client     damagedSeeder(LocalSettings());
    const auto damaged = damagedSeeder.DownloadAsync(source, damagedRoot);
    Require(damaged.WaitFor(15s), "Second local seed did not start");
    auto corrupted = payload;
    corrupted[kPieceSize] ^= 1;
    Write(damagedRoot / "payload/content.bin", corrupted);
    const std::array filePeers = {
        Peer{"127.0.0.1", damagedSeeder.ListenPort()},
        peers.front()
    };
    auto fileSettings            = LocalSettings();
    fileSettings.download_peers_ = 1;
    Client     fileClient(fileSettings);
    const auto fileRoot = root / fs::path(u8"文件下载");
    fs::create_directories(fileRoot / "payload");
    std::string partial = payload.substr(0, 2 * kPieceSize);
    partial[kPieceSize] ^= 1;
    Write(fileRoot / "payload/content.bin", partial);
    const auto        sourceUtf8 = torrentPath.u8string();
    const std::string sourceText(sourceUtf8.begin(), sourceUtf8.end());
    const auto        fromFile = fileClient.Download(sourceText, fileRoot, filePeers);
    const auto        output   = fromFile.GetOutputPath();
    Require(fromFile.GetProgress().phase_ == Phase::SEEDING, "Sync download did not seed");
    Require(
        output.is_absolute() && fs::equivalent(output, fileRoot / "payload"), "Wrong folder path");
    Require(Read(output / "content.bin") == payload, "Sync download differs");
    Require(Read(output / "tail.txt") == tail, "Sync tail differs");
    Require(!fs::exists(fileRoot / "payload/padding"), "Logical padding was written to disk");

    std::string                magnet = "magnet:?xt=urn:btih:";
    constexpr std::string_view kHex   = "0123456789abcdef";
    for (const unsigned char byte : Detail::Sha1(info)) {
        magnet += kHex[byte >> 4];
        magnet += kHex[byte & 15];
    }
    Client     magnetClient(LocalSettings());
    const auto magnetRoot = root / "magnet";
    const auto fromMagnet = magnetClient.DownloadAsync(magnet, magnetRoot, peers);
    const auto copy       = fromMagnet;
    Require(copy.WaitFor(30s), "Magnet metadata or payload transfer timed out");
    const auto progress = fromMagnet.GetProgress();
    Require(progress.IsDone() && progress.phase_ == Phase::SEEDING, "Async download did not seed");
    Require(fs::equivalent(progress.output_path_, magnetRoot / "payload"), "Wrong progress path");
    Require(progress.Percent() == 100.0, "Finished transfer did not report 100 percent");
    Require(
        progress.completed_bytes_ == static_cast<std::int64_t>(payload.size() + tail.size()),
        "Progress did not report the verified payload size");
    Require(
        progress.completed_bytes_ == progress.total_bytes_, "Completed size differs from total");
    Require(Read(magnetRoot / "payload/content.bin") == payload, "Magnet download differs");
    Require(Read(magnetRoot / "payload/tail.txt") == tail, "Magnet tail differs");

    fromMagnet.Cancel();
    copy.Wait();
    Require(copy.GetOutputPath() == progress.output_path_, "Stopping the seed cleared its path");
    Require(!copy.GetProgress().error_code_, "Stopping a finished seed reported an error");
    Require(fs::is_regular_file(magnetRoot / "payload/content.bin"), "Cancel deleted the payload");
}

/**
 * @brief Checks the one-argument entry point and captures relative paths at submission.
 * @param root Temporary working directory.
 */
void TestDefaultDestination(const fs::path& root) {
    const std::string metadata =
        "d4:infod6:lengthi0e4:name5:empty12:piece lengthi16384e6:pieces0:ee";
    Write(root / "default.torrent", metadata);
    const std::string nativeMetadata =
        "d4:infod6:lengthi0e4:name6:native12:piece lengthi16384e6:pieces0:ee";
    Write(root / "native.torrent", nativeMetadata);
    std::optional<Transfer> transfer;
    std::optional<Transfer> native;
    {
        Client     client(LocalSettings());
        const auto previous = fs::current_path();
        fs::current_path(root);
        try {
            transfer.emplace(client.DownloadAsync("default.torrent"));
            native.emplace(
                client.DownloadAsync(Source::FromFile("native.torrent"), "native-output"));
        } catch (...) {
            fs::current_path(previous);
            throw;
        }
        fs::current_path(previous);
        Require(transfer->WaitFor(5s), "Default download directory did not finish");
        Require(native->WaitFor(5s), "Native path used a different working directory");
    }

    const auto output = transfer->GetOutputPath();
    Require(
        output.is_absolute() && fs::equivalent(output, root / "downloads" / "empty"),
        "Wrong default output file path");
    Require(fs::is_regular_file(output), "Missing default payload after client destruction");
    Require(
        fs::equivalent(native->GetOutputPath(), root / "native-output" / "native"),
        "Native path overload did not capture the output directory");
    Require(transfer->GetProgress().Percent() == 100.0, "Empty payload did not complete");
}

/**
 * @brief Checks queued cancellation, FIFO promotion, and shutdown with work still in the queue.
 * @param root Temporary directory for the queued downloads.
 */
void TestQueue(const fs::path& root) {
    const auto noPeers =
        Source::FromMagnet("magnet:?xt=urn:btih:a123456789012345678901234567890123456789");
    const auto        file = root / "queue.torrent";
    const std::string metadata =
        "d4:infod6:lengthi0e4:name6:queued12:piece lengthi16384e6:pieces0:ee";
    Write(file, metadata);
    const auto source = Source::FromFile(file);

    auto settings              = LocalSettings();
    settings.active_downloads_ = 1;
    std::optional<Transfer> closed;
    {
        Client     client(settings);
        const auto active = client.DownloadAsync(noPeers, root);
        Require(!active.WaitFor(50ms), "Waiting magnet did not hold its worker slot");
        const auto canceled  = client.DownloadAsync(source, root / "canceled");
        const auto next      = client.DownloadAsync(source, root / "next");
        const auto duplicate = client.DownloadAsync(source, root / "duplicate");

        Require(
            next.GetProgress().phase_ == Phase::QUEUED, "Busy client did not queue the download");
        Require(next.GetOutputPath().empty(), "Queued download exposed an output path");
        canceled.Cancel();
        ExpectCanceled(canceled);
        Require(!fs::exists(root / "canceled"), "Canceled queue entry touched the destination");

        active.Cancel();
        ExpectCanceled(active);
        Require(next.WaitFor(5s), "Download did not start when the slot became free");
        Require(
            fs::equivalent(next.GetOutputPath(), root / "next" / "queued"),
            "Promoted task returned the wrong output file");
        ExpectFailed(duplicate, std::errc::operation_in_progress);

        const auto occupied = client.DownloadAsync(noPeers, root);
        Require(!occupied.WaitFor(50ms), "Second waiting magnet did not hold the slot");
        closed.emplace(client.DownloadAsync(source, root / "closed"));
        Require(closed->GetProgress().phase_ == Phase::QUEUED, "Shutdown test did not queue work");
    }
    ExpectCanceled(*closed);
    Require(!fs::exists(root / "closed"), "Client shutdown ran a queued transfer");
}

/**
 * @brief Exercises failures, timeout, duplicate identity, and shutdown with live handles.
 * @param root Temporary directory for this run.
 */
void TestLifecycle(const fs::path& root) {
    const auto missing = Source::FromFile(root / "missing.torrent");
    const auto noPeers =
        Source::FromMagnet("magnet:?xt=urn:btih:0123456789012345678901234567890123456789");
    std::optional<Transfer> closed;
    {
        Client client(LocalSettings());
        ExpectFailed(client.DownloadAsync(missing, root), std::errc::no_such_file_or_directory);
        ExpectFailed(
            client.DownloadAsync(Source::FromMagnet("invalid"), root), std::errc::invalid_argument);
        const auto        unsafe = root / "unsafe.torrent";
        const std::string traversal =
            "d4:infod6:lengthi0e4:name2:..12:piece lengthi16384e6:pieces0:ee";
        Write(unsafe, traversal);
        ExpectFailed(
            client.DownloadAsync(Source::FromFile(unsafe), root), std::errc::invalid_argument);
#if defined(_WIN32)
        for (const std::string name : {"NUL .txt", "ConOut$.dat", "com\xc2\xb9.log", "LPT\xc2\xb2"}) {
            Write(unsafe, "d4:infod6:lengthi0e4:name" + std::to_string(name.size()) + ":" +
                              name + "12:piece lengthi16384e6:pieces0:ee");
            ExpectFailed(
                client.DownloadAsync(Source::FromFile(unsafe), root), std::errc::invalid_argument);
        }
#endif
        const auto waiting = client.DownloadAsync(noPeers, root);
        const auto copy    = waiting;
        Require(!copy.WaitFor(50ms), "Absent peers unexpectedly completed the transfer");
        ExpectFailed(client.DownloadAsync(noPeers, root), std::errc::operation_in_progress);
        const auto deadline = std::chrono::steady_clock::now() + 2s;
        auto       progress = waiting.GetProgress();
        while (progress.retries_ == 0 && std::chrono::steady_clock::now() < deadline) {
            std::this_thread::sleep_for(10ms);
            progress = waiting.GetProgress();
        }
        Require(
            progress.retries_ != 0 && !progress.retry_reason_.empty() && progress.error_.empty(),
            "Temporary discovery failure was not exposed as retry progress");
        Require(!waiting.WaitFor(0ms), "A duplicate request disturbed an existing transfer");
        waiting.Cancel();
        copy.Cancel();
        ExpectCanceled(copy);
        closed.emplace(client.DownloadAsync(noPeers, root));
    }
    ExpectCanceled(*closed);
}

}

/**
 * @brief Runs the isolated loopback suite.
 * @return Zero on success, one on a failed check or exception.
 */
int main() {
    try {
        Require(
            IsCurrentSystemSupported() == XOS::SystemSupport::SUPPORTED,
            "Native torrent backend was not reported by the public header");
        const Workspace      workspace;
        const Detail::Digest expected = {
            static_cast<char>(0xa9),
            static_cast<char>(0x99),
            0x3e,
            0x36,
            0x47,
            0x06,
            static_cast<char>(0x81),
            0x6a,
            static_cast<char>(0xba),
            0x3e,
            0x25,
            0x71,
            0x78,
            0x50,
            static_cast<char>(0xc2),
            0x6c,
            static_cast<char>(0x9c),
            static_cast<char>(0xd0),
            static_cast<char>(0xd8),
            static_cast<char>(0x9d)};
        Require(Detail::Sha1("abc") == expected, "SHA-1 known vector mismatch");
        TestTransfers(workspace.path_);
        TestDefaultDestination(workspace.path_);
        TestQueue(workspace.path_);
        TestLifecycle(workspace.path_);
        std::cout << "BitTorrent loopback checks passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
