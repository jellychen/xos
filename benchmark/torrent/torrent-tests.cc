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
#include <vector>

#include "../../components/torrent/digest.h"
#include "../../components/torrent/socket.h"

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

    /** @brief Root for test metadata, source payload, and downloads. */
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
          .enable_trackers_ = false
    };
}

/**
 * @brief Waits for the engine's ephemeral loopback listener.
 * @param client Seeder session.
 * @return Port assigned by the operating system.
 */
std::uint16_t WaitForPort(const Client& client) {
    const auto end = std::chrono::steady_clock::now() + 5s;
    do {
        if (const auto port = client.ListenPort()) {
            return port;
        }
        std::this_thread::sleep_for(10ms);
    } while (std::chrono::steady_clock::now() < end);
    throw std::runtime_error("BitTorrent loopback listener did not start");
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
        Require(transfer.GetProgress().phase_ == Phase::CANCELED, "Missing canceled phase");
        return;
    }
    throw std::runtime_error("Canceled torrent completed successfully");
}

/**
 * @brief Checks that a failed job wakes waiters and records an error.
 * @param transfer Transfer submitted with an invalid source or destination.
 */
void ExpectFailed(const Transfer& transfer) {
    try {
        if (!transfer.WaitFor(5s)) {
            throw std::runtime_error("Failed torrent did not wake a waiting handle");
        }
    } catch (const std::exception&) {
        const auto progress = transfer.GetProgress();
        Require(
            progress.phase_ == Phase::FAILED && !progress.error_.empty(),
            "Missing failed phase or diagnostic");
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

    const auto            stream = payload + tail;
    std::string           hashes;
    constexpr std::size_t kPieceSize = 16 * 1024;
    for (std::size_t offset = 0; offset < stream.size(); offset += kPieceSize) {
        const auto digest = Detail::Sha1(std::string_view(stream).substr(offset, kPieceSize));
        hashes.append(digest.data(), digest.size());
    }
    const auto info = "d5:filesld6:lengthi" + std::to_string(payload.size()) +
                      "e4:pathl11:content.bineed6:lengthi" + std::to_string(tail.size()) +
                      "e4:pathl8:tail.txteee4:name7:payload12:piece lengthi16384e6:pieces" +
                      std::to_string(hashes.size()) + ":" + hashes + 'e';
    const auto metadata    = "d4:info" + info + 'e';
    const auto torrentPath = root / fs::path(u8"种子.torrent");
    Write(torrentPath, metadata);

    const auto source = Source::FromFile(torrentPath);
    Client     seeder(LocalSettings());
    const auto seed = seeder.DownloadAsync(source, seedRoot);
    Require(seed.WaitFor(15s), "Existing payload did not enter seeding");
    const std::array peers = {
        Peer{"127.0.0.1", WaitForPort(seeder)}
    };

    Client     fileClient(LocalSettings());
    const auto fileRoot = root / fs::path(u8"文件下载");
    const auto fromFile = fileClient.Download(source, fileRoot, peers);
    Require(fromFile.GetProgress().phase_ == Phase::SEEDING, "Sync download did not seed");
    Require(Read(fileRoot / "payload/content.bin") == payload, "Sync download differs");
    Require(Read(fileRoot / "payload/tail.txt") == tail, "Sync tail differs");

    std::string                magnet = "magnet:?xt=urn:btih:";
    constexpr std::string_view kHex   = "0123456789abcdef";
    for (const unsigned char byte : Detail::Sha1(info)) {
        magnet += kHex[byte >> 4];
        magnet += kHex[byte & 15];
    }
    Client     magnetClient(LocalSettings());
    const auto magnetRoot = root / "magnet";
    const auto fromMagnet =
        magnetClient.DownloadAsync(Source::FromMagnet(magnet), magnetRoot, peers);
    const auto copy = fromMagnet;
    Require(copy.WaitFor(30s), "Magnet metadata or payload transfer timed out");
    const auto progress = fromMagnet.GetProgress();
    Require(progress.phase_ == Phase::SEEDING, "Async download did not seed");
    Require(
        progress.completed_bytes_ == static_cast<std::int64_t>(payload.size() + tail.size()),
        "Progress did not report the verified payload size");
    Require(
        progress.completed_bytes_ == progress.total_bytes_, "Completed size differs from total");
    Require(Read(magnetRoot / "payload/content.bin") == payload, "Magnet download differs");
    Require(Read(magnetRoot / "payload/tail.txt") == tail, "Magnet tail differs");

    fromMagnet.Cancel();
    copy.Wait();
    Require(fs::is_regular_file(magnetRoot / "payload/content.bin"), "Cancel deleted the payload");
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
        ExpectFailed(client.DownloadAsync(missing, root));
        ExpectFailed(client.DownloadAsync(Source::FromMagnet("invalid"), root));
        const auto waiting = client.DownloadAsync(noPeers, root);
        const auto copy    = waiting;
        Require(!copy.WaitFor(50ms), "Absent peers unexpectedly completed the transfer");
        ExpectFailed(client.DownloadAsync(noPeers, root));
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
        TestLifecycle(workspace.path_);
        std::cout << "BitTorrent loopback checks passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
