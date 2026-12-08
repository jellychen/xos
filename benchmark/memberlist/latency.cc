/**
 * @file latency.cc
 * @brief Measures local synchronous ping and asynchronous TCP send latency.
 */

#include <memberlist/memberlist.h>

#include <algorithm>
#include <array>
#include <iostream>

namespace {

namespace Gossip = XOS::Memberlist;
using namespace std::chrono_literals;

/**
 * @brief Formats observed latency for a sample.
 * @param label Name of the measured operation.
 * @param sample Samples in microseconds, sorted by this function.
 */
void Report(std::string_view label, std::vector<double>& sample) {
    std::ranges::sort(sample);
    std::cout << label << " p50=" << sample[sample.size() / 2]
              << " us p95=" << sample[(sample.size() * 95 / 100)] << " us n=" << sample.size()
              << '\n';
}

/**
 * @brief Repeats one operation and measures its end-to-end latency.
 * @param operation Callable returning true on completion.
 * @param count Number of repetitions.
 * @return Samples in microseconds, or an empty vector after an error.
 */
template <typename Operation>
std::vector<double> Measure(const Operation& operation, std::size_t count) {
    std::vector<double> sample;
    sample.reserve(count);
    for (std::size_t index = 0; index < count; ++index) {
        const auto start = Gossip::Clock::now();
        if (!operation()) {
            return {};
        }
        const auto elapsed = Gossip::Clock::now() - start;
        sample.push_back(std::chrono::duration<double, std::micro>(elapsed).count());
    }
    return sample;
}

}

/**
 * @brief Runs the benchmark against two native IPv4 loopback peers.
 * @return Zero when all operations succeeded.
 */
int main() {
    std::error_code error;
    auto            config     = Gossip::Config::DefaultLocalConfig("latency-server");
    config.bind_.port_         = 0;
    config.gossip_interval_    = 0ms;
    config.probe_interval_     = 0ms;
    config.push_pull_interval_ = 0ms;
    config.enable_compression_ = false;
    auto server                = Gossip::Memberlist::Create(config, error);
    if (!server || server->Start()) {
        std::cerr << "Cannot start server: " << error.message() << '\n';
        return 1;
    }

    config.name_ = "latency-client";
    auto client  = Gossip::Memberlist::Create(config, error);
    if (!client || client->Start()) {
        std::cerr << "Cannot start client: " << error.message() << '\n';
        return 1;
    }
    const auto       peer = server->LocalNode();
    const std::array seeds{peer.address_};
    if (!client->Join(seeds, 2s)) {
        return 1;
    }

    auto pings = Measure(
        [&] { return static_cast<bool>(client->Ping(peer.address_, peer.name_, 1s)); }, 200);
    const Gossip::Bytes data(64 * 1024, 1);
    auto                writes = Measure(
        [&] {
            auto result = client->SendReliableAsync(peer.address_, data, 1s).get();
            return static_cast<bool>(result);
        },
        100);
    if (pings.empty() || writes.empty()) {
        return 1;
    }
    Report("UDP ping", pings);
    Report("TCP write (64 KiB)", writes);
    return 0;
}
