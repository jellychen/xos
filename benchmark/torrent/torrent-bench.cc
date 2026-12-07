/**
 * @file torrent-bench.cc
 * @brief Times one verified download from a controlled BitTorrent peer.
 */

#include <torrent/torrent.h>

#include <array>
#include <charconv>
#include <chrono>
#include <cstdint>
#include <iostream>
#include <stdexcept>
#include <string_view>

/**
 * @brief Downloads a fixture from the benchmark's loopback peer.
 * @param argc Number of command-line arguments.
 * @param argv Program name, metainfo path, destination, and peer port.
 * @return Zero on completion, otherwise a nonzero exit code and diagnostic.
 */
int main(int argc, char** argv) {
    using namespace XOS::Torrent;
    using namespace std::chrono_literals;

    if (argc != 4) {
        std::cerr << "Usage: torrent_bench <torrent> <destination> <peer-port>\n";
        return 2;
    }
    try {
        const std::string_view text   = argv[3];
        std::uint16_t          port   = 0;
        const auto             end    = text.data() + text.size();
        const auto             parsed = std::from_chars(text.data(), end, port);
        if (parsed.ec != std::errc{} || parsed.ptr != end || port == 0) {
            throw std::invalid_argument("Invalid peer port");
        }

        Settings settings;
        settings.listen_          = {"127.0.0.1", 0};
        settings.enable_trackers_ = false;
        settings.enable_dht_      = false;
        Client           client(settings);
        const std::array peers = {
            Peer{"127.0.0.1", port}
        };
        const auto start    = std::chrono::steady_clock::now();
        const auto transfer = client.DownloadAsync(Source::FromFile(argv[1]), argv[2], peers);
        if (!transfer.WaitFor(240s)) {
            const auto progress = transfer.GetProgress();
            std::cerr << "Timed out after " << progress.completed_bytes_ << " verified bytes. "
                      << progress.retry_reason_ << '\n';
            return 1;
        }
        const std::chrono::duration<double> elapsed = std::chrono::steady_clock::now() - start;
        std::cout << elapsed.count() << '\n';
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
