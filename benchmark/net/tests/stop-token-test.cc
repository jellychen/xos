#include "../../../components/net/core/stop-token.h"

#include <atomic>
#include <chrono>
#include <functional>
#include <future>
#include <iostream>
#include <optional>
#include <stdexcept>

namespace {

using namespace std::chrono_literals;

void Expect(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

void TestStopState() {
    Net::StopToken abandoned;
    {
        Net::StopSource source;
        auto copy = source;
        abandoned = copy.get_token();
        Expect(abandoned.stop_possible() && !abandoned.stop_requested(), "copied source lost state");
    }
    Expect(!abandoned.stop_possible(), "token kept an abandoned source active");

    Net::StopSource source;
    const auto token = source.get_token();
    int calls = 0;
    auto count = [&]() noexcept { ++calls; };
    {
        Net::StopCallback<decltype(count)> removed(token, count);
    }
    Net::StopCallback<decltype(count)> first(token, count);
    Expect(source.request_stop(), "first request did not stop the source");
    Expect(!source.request_stop() && calls == 1, "removed or repeated callback ran");
    Net::StopCallback<decltype(count)> late(token, count);
    source = Net::StopSource(Net::NoStopState);
    Expect(token.stop_possible() && token.stop_requested() && calls == 2, "late callback lost stop");
}

void TestSelfRemoval() {
    Net::StopSource source;
    std::optional<Net::StopCallback<std::function<void()>>> registration;
    int calls = 0;
    registration.emplace(source.get_token(), [&]() noexcept {
        registration.reset();
        ++calls;
    });
    Expect(source.request_stop() && calls == 1 && !registration, "callback could not remove itself");
}

void TestConcurrentRemoval() {
    Net::StopSource source;
    std::promise<void> entered;
    std::promise<void> release;
    auto allowReturn = release.get_future();
    auto callback = [&]() noexcept {
        entered.set_value();
        allowReturn.wait();
    };
    std::optional<Net::StopCallback<decltype(callback)>> registration;
    registration.emplace(source.get_token(), callback);
    auto request = std::async(std::launch::async, [source] { return source.request_stop(); });
    entered.get_future().wait();
    const bool rejectedDuplicate = !source.request_stop();
    std::promise<void> removing;
    auto remove = std::async(std::launch::async, [&] {
        removing.set_value();
        registration.reset();
    });
    removing.get_future().wait();
    const auto status = remove.wait_for(25ms);
    release.set_value();
    remove.get();
    const bool stopped = request.get();
    Expect(status == std::future_status::timeout, "destruction returned with callback still active");
    Expect(stopped && rejectedDuplicate, "concurrent stop request was accepted twice");
}

}  // namespace

int main() {
    try {
        TestStopState();
        TestSelfRemoval();
        TestConcurrentRemoval();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
