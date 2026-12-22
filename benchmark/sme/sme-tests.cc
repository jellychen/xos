/**
 * @file sme-tests.cc
 * @brief Verify bounded delivery, lease ownership and independent process recovery.
 */

#include "child.h"

#include <sme/sme.h>

#include <algorithm>
#include <chrono>
#include <cstring>
#include <thread>
#include <vector>

namespace {

using namespace XOS::Sme;
using namespace std::chrono_literals;

/**
 * @brief Produce a pool large enough for concurrent large-frame readers.
 * @return Deterministic test settings.
 */
Options Large() {
    Options options;
    options.capacity_ = 4 * 1024 * 1024;
    options.slots_    = 4;
    options.depth_    = 2;
    return options;
}

/**
 * @brief Wait for independent workers to finish opening their ports.
 * @param port Endpoint used for discovery.
 * @param count Required simultaneous participants.
 */
void Ready(const Port& port, std::size_t count) {
    const auto limit = std::chrono::steady_clock::now() + 10s;
    while (port.Peers().size() < count) {
        REQUIRE(std::chrono::steady_clock::now() < limit);
        std::this_thread::sleep_for(1ms);
    }
}

/**
 * @brief Verify queue pressure, pinning, role isolation, deadlines and schema matching.
 * @param name Isolated service name.
 */
void CheckPool(const std::string& name) {
    Options options;
    options.slots_    = 2;
    options.depth_    = 1;
    options.capacity_ = 10;
    options.mode_     = OpenMode::OPEN;
    REQUIRE(Subscribe(name, options).GetError() == std::errc::no_such_file_or_directory);
    options.mode_ = OpenMode::CREATE;
    auto pub      = Publish(name, options);
    REQUIRE(pub && Publish(name, options).GetError() == std::errc::file_exists);
    options.mode_   = OpenMode::OPEN;
    options.schema_ = 1;
    REQUIRE(Subscribe(name, options).GetError() == std::errc::protocol_error);
    options.schema_ = 0;
    auto first      = Subscribe(name, options);
    auto second     = Subscribe(name, options);
    REQUIRE(first && second && !first->Borrow(1) && !pub->Receive());
    REQUIRE(pub->Borrow(11).GetError() == std::errc::message_size);
    REQUIRE(first->Receive(2ms).GetError() == std::errc::timed_out);
    {
        auto cancelled = pub->Borrow(10);
        REQUIRE(cancelled && !pub->Borrow(1));
    }
    REQUIRE(pub->Send("first"));
    auto old = first->Receive();
    REQUIRE(old && old->Text() == "first");
    auto next = pub->Borrow(4);
    REQUIRE(next);
    std::memcpy(next->Bytes().data(), "next", 4);
    REQUIRE(!next->Send() && !first->Receive() && next->Bytes().size() == 4);
    REQUIRE(second->Receive()->Text() == "first");
    REQUIRE(next->Send() && next->Bytes().empty() && !next->Send());
    REQUIRE(first->Receive()->Text() == "next");
    REQUIRE(!pub->Borrow(1));
    REQUIRE(second->Receive()->Text() == "next");
    REQUIRE(pub->Borrow(1) && old->Text() == "first");
}

/**
 * @brief Check late join history, scoped views and both lossy policies.
 * @param name Isolated service name.
 */
void CheckHistory(const std::string& name) {
    for (auto policy : {Overflow::DROP_OLDEST, Overflow::SKIP}) {
        Options options;
        options.history_  = 2;
        options.depth_    = 2;
        options.overflow_ = policy;
        auto pub          = Publish(name, options);
        REQUIRE(pub && pub->Send("a") && pub->Send("b") && pub->Send("c"));
        auto sub = Subscribe(name, options);
        REQUIRE(sub && pub->Send("d"));
        REQUIRE(sub->Receive()->Text() == (policy == Overflow::SKIP ? "b" : "c"));
        REQUIRE(sub->Receive()->Text() == (policy == Overflow::SKIP ? "c" : "d"));
        REQUIRE(sub->Peers()[1].dropped_ == 1);
    }
    auto retained = [&] {
        auto pub = Publish(name);
        auto sub = Subscribe(name);
        REQUIRE(pub && sub && pub->Send("live"));
        return sub->Receive();
    }();
    REQUIRE(retained && retained->Text() == "live");
}

/**
 * @brief Fill all 256 entries, wrap the head and restore FIFO order during discovery.
 * @param name Isolated service name.
 */
void CheckRing(const std::string& name) {
    Options options;
    options.capacity_ = 1;
    options.slots_    = kMaxSlots;
    options.depth_    = kMaxSlots;
    auto pub          = Publish(name, options);
    auto sub          = Subscribe(name, options);
    REQUIRE(pub && sub);
    for (unsigned round = 0; round < 3; ++round) {
        for (unsigned i = 0; i < kMaxSlots; ++i) {
            REQUIRE(pub->Send("x", i));
        }
        REQUIRE(!pub->Borrow(1));
        for (unsigned i = 0; i < kMaxSlots; ++i) {
            if (i == 31) {
                REQUIRE(sub->Peers()[1].queued_ == kMaxSlots - i);
            }
            auto sample = sub->Receive();
            REQUIRE(sample && sample->Info().key_ == i);
        }
        REQUIRE(!sub->Receive());
    }
}

/**
 * @brief Verify correlation, old-client rejection and same-name pattern isolation.
 * @param name Isolated service name.
 */
void CheckServices(const std::string& name) {
    auto server   = Serve(name);
    auto writer   = Writer(name);
    auto reader   = Reader(name);
    auto listener = Listen(name);
    auto notifier = Notifier(name);
    REQUIRE(server && writer && reader && listener && notifier && !Writer(name));
    REQUIRE(writer->Send("before", 9));
    auto before = reader->Read(9);
    REQUIRE(before && reader->Read(9) && !reader->Read(10));
    REQUIRE(writer->Send("after", 9));
    REQUIRE(reader->Read(9, 1s, before->Info().sequence_)->Text() == "after");
    REQUIRE(before->Text() == "before");
    WaitSet set;
    REQUIRE(set.Attach(listener.GetValue()) == 0 && !set.Wait());
    REQUIRE(notifier->Notify(42));
    REQUIRE(set.Wait(1s).GetValue() == 0 && listener->Receive()->Info().key_ == 42);
    REQUIRE(set.Every(1ms) == 1 && set.Wait(1s).GetValue() == 1);
    set.Clear();
    REQUIRE(!set.Wait());
    auto abandoned = [&] {
        auto client = Connect(name);
        REQUIRE(client && client->Send("gone"));
        return server->Receive();
    }();
    auto client = Connect(name);
    auto reply  = server->Borrow(0);
    REQUIRE(client && abandoned && reply);
    REQUIRE(
        server->Respond(abandoned.GetValue(), std::move(reply).GetValue()).GetError() ==
        std::errc::not_connected);
    auto first  = client->Send("first");
    auto second = client->Send("second");
    auto one    = server->Receive();
    auto two    = server->Receive();
    REQUIRE(first && second && one && two);
    REQUIRE(server->Respond(two.GetValue(), std::move(reply).GetValue(), 2));
    for (unsigned i = 0; i < 2; ++i) {
        auto answer = server->Borrow(0);
        REQUIRE(answer && server->Respond(one.GetValue(), std::move(answer).GetValue(), i));
        REQUIRE(client->Receive(1s, first.GetValue())->Info().key_ == i);
    }
    REQUIRE(client->Receive(1s, second.GetValue())->Info().key_ == 2);
}

/**
 * @brief Run a worker after exec, resolving the service only by name.
 * @param mode Worker scenario.
 * @param name Name provided by the parent.
 */
void Worker(std::string_view mode, const std::string& name) {
    if (mode == "consume") {
        /*
         * Join a publisher with non-default bounds using only its logical name.
         */
        auto services = Discover();
        REQUIRE(services);
        const auto match =
            std::find_if(services->begin(), services->end(), [&](const Service& entry) {
                return entry.name_ == name && entry.pattern_ == Pattern::PUBLISH_SUBSCRIBE;
            });
        REQUIRE(match != services->end() && match->options_.capacity_ == Large().capacity_);
        auto sub = Subscribe(name, match->options_);
        REQUIRE(sub);
        for (unsigned i = 1; i <= 12; ++i) {
            auto frame = sub->Receive(10s);
            REQUIRE(frame && frame->Info().sequence_ == i);
            const auto bytes = frame->Bytes();
            REQUIRE(bytes.size() == Large().capacity_ - i);
            REQUIRE(std::all_of(bytes.begin(), bytes.end(), [i](std::byte value) {
                return value == std::byte(i);
            }));
        }
    } else if (mode == "crash") {
        auto sub = Subscribe(name, Large());
        auto pub = Publish(name, Large());
        REQUIRE(sub && pub);
        auto frame = sub->Receive(10s);
        auto loan  = pub->Borrow(1);
        REQUIRE(frame && loan);

        /*
         * Bypass destructors with both a read pin and a writable sample outstanding.
         */
        std::_Exit(0);
    } else if (mode == "services") {
        auto server = Serve(name);
        auto state  = Reader(name);
        auto signal = Notifier(name);
        REQUIRE(server && state && signal && signal->Notify(12));
        auto request = server->Receive(10s);
        auto sample  = state->Read(3, 10s);
        REQUIRE(request && sample && request->Text() == "lookup" && sample->Text() == "ready");
        auto loan = server->Borrow(1);
        REQUIRE(loan);
        loan->Bytes()[0] = sample->Bytes()[0];
        REQUIRE(server->Respond(request.GetValue(), std::move(loan).GetValue()));
    } else if (mode == "produce") {
        auto pub = Publish(name);
        REQUIRE(pub);
        for (std::uint64_t i = 0; i < 2000; ++i) {
            REQUIRE(pub->Send("burst", i, 10s));
        }
    } else {
        REQUIRE(false);
    }
}

/**
 * @brief Verify fanout, ordered concurrent writers and crash recovery.
 * @param executable Executable to launch.
 * @param name Isolated service name.
 */
void CheckProcesses(const char* executable, const std::string& name) {
    {
        Options options;
        options.spin_count_ = 0;
        auto client         = Connect(name, options);
        auto writer         = Writer(name, options);
        auto listener       = Listen(name, options);
        REQUIRE(client && writer && listener);
        const auto worker       = Start(executable, "services", name);
        auto       notification = listener->Receive(10s);
        REQUIRE(notification && notification->Info().key_ == 12);
        auto id = client->Send("lookup");
        REQUIRE(id && writer->Send("ready", 3));
        auto reply = client->Receive(10s, id.GetValue());
        REQUIRE(reply && reply->Text() == "r");
        Join(worker);
    }
    {
        auto pub = Publish(name, Large());
        REQUIRE(pub);
        const auto first  = Start(executable, "consume", name);
        const auto second = Start(executable, "consume", name);
        Ready(pub.GetValue(), 3);
        for (unsigned i = 1; i <= 12; ++i) {
            auto loan = pub->Borrow(Large().capacity_ - i, 10s);
            REQUIRE(loan);
            std::memset(loan->Bytes().data(), i, loan->Bytes().size());
            REQUIRE(loan->Send(i, 10s));
        }
        Join(first);
        Join(second);
        const auto crash = Start(executable, "crash", name);
        Ready(pub.GetValue(), 3);
        REQUIRE(pub->Send("hold"));
        Join(crash);
        REQUIRE(pub->Reclaim() == 2 && pub->Peers().size() == 1);
        for (unsigned i = 0; i < 10; ++i) {
            REQUIRE(pub->Send("again"));
        }
    }
    auto sub = Subscribe(name);
    REQUIRE(sub);
    const auto    first  = Start(executable, "produce", name);
    const auto    second = Start(executable, "produce", name);
    std::uint64_t counts[kMaxPorts + 1]{};
    for (unsigned i = 1; i <= 4000; ++i) {
        auto message = sub->Receive(10s);
        REQUIRE(message && message->Text() == "burst" && message->Info().sequence_ == i);
        const auto& info = message->Info();
        REQUIRE(info.source_ <= kMaxPorts && info.key_ == counts[info.source_]++);
    }
    Join(first);
    Join(second);
    REQUIRE(counts[2] == 2000 && counts[3] == 2000);
}

}  // namespace

/**
 * @brief Execute the native end-to-end verification or an independent worker.
 * @param argc Argument count.
 * @param argv Program path and optional worker role and service name.
 * @return Zero on success.
 */
int main(int argc, char** argv) {
    if (argc == 3) {
        Worker(argv[1], argv[2]);
        return 0;
    }
    REQUIRE(IsCurrentSystemSupported() == SystemSupport::SUPPORTED);
    const auto name =
        "sme/test/" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
    Options invalid;
    invalid.capacity_ = SIZE_MAX;
    REQUIRE(!Subscribe("") && !Publish(name, invalid));
#if defined(_WIN32)
    REQUIRE(!Discover(0, std::string("bad\0path", 8)));
    REQUIRE(!Discover(0, "\xff"));
    Options malformed;
    malformed.directory_ = "\xff";
    REQUIRE(!Publish(name, malformed));
#endif
    CheckPool(name);
    CheckHistory(name);
    CheckRing(name);
    CheckServices(name);
    CheckProcesses(argv[0], name);
    std::puts("SME tests passed");
    return 0;
}
