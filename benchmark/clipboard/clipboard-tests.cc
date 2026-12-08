/**
 * @file clipboard-tests.cc
 * @brief Checks portable clipboard payloads and backend support without touching user data.
 */

#include <components/clipboard/clipboard.h>
#include <components/clipboard/host.h>

#include <array>
#include <cstddef>
#include <cstdio>
#include <latch>
#include <stdexcept>
#include <string>
#include <thread>

namespace {

using namespace XOS::Clipboard;

/**
 * @brief Verify that named formats coexist and clipboard data owns its values.
 * @return True if every representation survives separately.
 */
bool TestRepresentations() {
    Data                       data;
    std::string                text = "caf\xc3\xa9";
    constexpr std::string_view html = "<p>hello</p>";
    constexpr std::array       bytes{std::byte{0}, std::byte{1}, std::byte{255}};
    if (data.SetText(text) || data.Set(kHtml, std::as_bytes(std::span(html))) ||
        data.Set("application/x-xos-example", bytes)) {
        return false;
    }
    text.clear();
    auto       copy   = data;
    const auto binary = copy.Get("application/x-xos-example");
    return copy.GetText() == "caf\xc3\xa9" && copy.Get(kHtml)->size() == html.size() && binary &&
           binary->size() == bytes.size() && binary->back() == std::byte{255};
}

/**
 * @brief Exercise failed updates, borrowed replacement, and a present empty format.
 * @return True when validation leaves existing data intact.
 */
bool TestValidation() {
    Data data;
    if (data.SetText("original") || data.SetText("\xc0\x80") != std::errc::invalid_argument ||
        data.Set("text/plain;charset=utf-8", {}) != std::errc::invalid_argument ||
        data.SetText(std::string_view("a\0b", 3)) != std::errc::invalid_argument ||
        data.GetText() != "original" || data.Set(kText, *data.Get(kText)) || data.SetText("") ||
        !data.GetText() || !data.GetText()->empty()) {
        return false;
    }
    for (std::size_t i = 1; i < Data::kMaxFormats; ++i) {
        if (data.Set("application/x-test-" + std::to_string(i), {})) {
            return false;
        }
    }
    return data.Set("application/x-limit", {}) == std::errc::message_size &&
           !data.SetText("updated") && data.GetText() == "updated";
}

/**
 * @brief Verify that a provider-free build reports unsupported operations.
 * @return True when the fallback reports that it cannot access a system clipboard.
 */
bool TestUnavailableBackend() {
    if (IsCurrentSystemSupported() != XOS::SystemSupport::UNSUPPORTED) {
        return true;
    }
    const auto read = Read();
    return !read && read.GetError() == std::errc::operation_not_supported &&
           Write(Data{}) == std::errc::operation_not_supported;
}

/**
 * @brief Verify host routing and that text reads request only the text representation.
 * @return True when reads, writes and provider replacement preserve their contract.
 */
bool TestHost() {
    auto host = std::make_shared<Host>();
    if (SetHost(host) != std::errc::invalid_argument) {
        return false;
    }
    Data stored;
    bool singleFormat = false;
    host->read_       = [&](std::string_view format) {
        singleFormat = format == kText;
        return ReadResult::Success(stored);
    };
    host->write_ = [&](const Data& data) {
        stored = data;
        return std::error_code{};
    };
    if (SetHost(host)) {
        return false;
    }
    const auto written = WriteText("host clipboard");
    const auto read    = ReadText();
    const auto invalid = Read("text/plain;charset=utf-8");
    const auto reset   = SetHost(nullptr);
    return !written && read && read.GetValue() == "host clipboard" && !invalid &&
           invalid.GetError() == std::errc::invalid_argument && singleFormat && !reset;
}

/**
 * @brief Check reentrancy, parallel calls, and provider lifetime during a handoff.
 * @return True if only the original callback runs before the operation finishes.
 */
bool TestConcurrentHostOperations() {
    std::latch entered(1);
    std::latch resume(1);
    bool       reentryRejected = false;
    bool       originalRead    = false;
    auto       first           = std::make_shared<Host>();
    first->read_               = [&](std::string_view) {
        reentryRejected = WriteText("reentrant") == std::errc::device_or_resource_busy;
        entered.count_down();
        resume.wait();
        Data data;
        if (const auto error = data.SetText("original")) {
            return ReadResult::Failure(error);
        }
        return ReadResult::Success(std::move(data));
    };
    first->write_ = [](const Data&) { return std::make_error_code(std::errc::io_error); };
    if (SetHost(first)) {
        return false;
    }

    auto second   = std::make_shared<Host>();
    second->read_ = [](std::string_view) {
        Data data;
        if (const auto error = data.SetText("replacement")) {
            return ReadResult::Failure(error);
        }
        return ReadResult::Success(std::move(data));
    };
    second->write_ = [](const Data&) { return std::error_code{}; };
    std::jthread worker([&]() {
        const auto result = ReadText();
        originalRead      = result && result.GetValue() == "original";
    });

    entered.wait();
    const auto replacement   = SetHost(second);
    const auto parallelRead  = ReadText();
    const auto parallelWrite = WriteText("parallel");
    first.reset();
    resume.count_down();
    worker.join();

    const auto replacedRead = ReadText();
    const auto reset        = SetHost(nullptr);
    return !replacement && !parallelRead &&
           parallelRead.GetError() == std::errc::device_or_resource_busy &&
           parallelWrite == std::errc::device_or_resource_busy && reentryRejected && originalRead &&
           replacedRead && replacedRead.GetValue() == "replacement" && !reset;
}

/**
 * @brief Verify owned input, provider handoff, and a completion that issues its next operation.
 * @return True when a worker's submitted task runs on the host thread against its original
 * provider.
 */
bool TestAsyncHost() {
    const auto            owner = std::this_thread::get_id();
    std::function<void()> pending;
    std::string           written;
    bool                  completed = false;
    auto                  host      = std::make_shared<Host>();
    host->read_                     = [&](std::string_view mime) {
        Data data;
        if (mime != kText || std::this_thread::get_id() != owner) {
            return ReadResult::Failure(std::make_error_code(std::errc::operation_not_permitted));
        }
        if (const auto error = data.SetText(written)) {
            return ReadResult::Failure(error);
        }
        return ReadResult::Success(std::move(data));
    };
    host->write_ = [&](const Data& data) {
        if (std::this_thread::get_id() != owner) {
            return std::make_error_code(std::errc::operation_not_permitted);
        }
        written = data.GetText().value_or("");
        return std::error_code{};
    };
    host->dispatch_ = [&](std::function<void()> task) {
        if (std::this_thread::get_id() == owner) {
            task();
        } else {
            pending = std::move(task);
        }
        return std::error_code{};
    };
    if (SetHost(host)) {
        return false;
    }

    std::jthread worker([&]() {
        const std::string local = "owned";
        WriteTextAsync(local, [&](std::error_code error) {
            const auto read = ReadText();
            completed       = !error && read && read.GetValue() == "owned";
        });
    });
    worker.join();
    if (!pending || completed) {
        static_cast<void>(SetHost(nullptr));
        return false;
    }
    pending();
    pending               = {};
    bool         retained = false;
    std::jthread reader([&]() {
        ReadTextAsync(
            [&](TextResult result) { retained = result && result.GetValue() == "owned"; });
    });
    reader.join();
    const auto reset = SetHost(nullptr);
    host.reset();
    if (pending) {
        pending();
    }
    return completed && retained && !reset;
}

/**
 * @brief Check that a rejected task delivers the scheduler error on the caller thread.
 * @return True when completion runs once and no clipboard callback is invoked.
 */
bool TestAsyncRejected() {
    auto host    = std::make_shared<Host>();
    int  invoked = 0;
    host->read_  = [&](std::string_view) {
        ++invoked;
        return ReadResult::Success(Data{});
    };
    host->write_ = [&](const Data&) {
        ++invoked;
        return std::error_code{};
    };
    host->dispatch_ = [](std::function<void()>) {
        return std::make_error_code(std::errc::not_connected);
    };
    if (SetHost(host)) {
        return false;
    }
    int completed = 0;
    ReadAsync([&](ReadResult result) {
        if (!result && result.GetError() == std::errc::not_connected) {
            ++completed;
        }
    });
    WriteAsync(Data{}, [&](std::error_code error) {
        if (error == std::errc::not_connected) {
            ++completed;
        }
    });
    ReadAsync(
        [&](ReadResult result) {
            if (!result && result.GetError() == std::errc::invalid_argument) {
                ++completed;
            }
        },
        "text/plain;charset=utf-8");
    const auto reset = SetHost(nullptr);
    return !reset && invoked == 0 && completed == 3;
}

/**
 * @brief Verify that an active synchronous read defers a burst of asynchronous writes.
 * @return True when every write and completion is delivered once and in submission order.
 */
bool TestAsyncQueue() {
    constexpr int    count = 512;
    std::latch       entered(1);
    std::latch       resume(1);
    std::vector<int> writes;
    std::vector<int> completed;
    writes.reserve(count);
    completed.reserve(count);
    auto host   = std::make_shared<Host>();
    host->read_ = [&](std::string_view) {
        entered.count_down();
        resume.wait();
        return ReadResult::Success(Data{});
    };
    host->write_ = [&](const Data& item) {
        writes.push_back(std::stoi(std::string(item.GetText().value_or("-1"))));
        return std::error_code{};
    };
    if (SetHost(host)) {
        return false;
    }
    // The installed snapshot must not observe changes that the caller makes to its Host.
    host->write_ = [](const Data&) { return std::make_error_code(std::errc::io_error); };
    std::jthread worker([] { static_cast<void>(ReadText()); });
    entered.wait();
    for (int index = 0; index < count; ++index) {
        WriteTextAsync(std::to_string(index), [&, index](std::error_code error) {
            completed.push_back(error ? -1 : index);
        });
    }
    const bool deferred = writes.empty() && completed.empty();
    resume.count_down();
    worker.join();
    const auto reset = SetHost(nullptr);
    if (!deferred || reset || writes != completed || writes.size() != count) {
        return false;
    }
    for (int index = 0; index < count; ++index) {
        if (writes[index] != index) {
            return false;
        }
    }
    return true;
}

/**
 * @brief Check that competing submissions all run and no callback overlaps the next operation.
 * @return True when every operation completes exactly once under concurrent load.
 */
bool TestParallelSubmissions() {
    constexpr int threads   = 6;
    constexpr int perThread = 80;
    std::latch    start(1);
    // These counters are confined to the serialized queue until all workers join.
    int  written   = 0;
    int  completed = 0;
    bool correct   = true;
    auto host      = std::make_shared<Host>();
    host->read_    = [](std::string_view) { return ReadResult::Success(Data{}); };
    host->write_   = [&](const Data&) {
        correct = correct && written == completed;
        ++written;
        return std::error_code{};
    };
    if (SetHost(host)) {
        return false;
    }
    std::vector<std::jthread> workers;
    for (int index = 0; index < threads; ++index) {
        workers.emplace_back([&]() {
            start.wait();
            for (int item = 0; item < perThread; ++item) {
                WriteAsync(Data{}, [&](std::error_code error) {
                    correct = correct && !error && written == completed + 1;
                    ++completed;
                });
            }
        });
    }
    start.count_down();
    workers.clear();
    const auto reset = SetHost(nullptr);
    return !reset && correct && written == threads * perThread && written == completed;
}

/**
 * @brief Check that a callback already delivered by the host cannot complete again.
 * @return True when a late dispatch error and repeated task invocation are ignored.
 */
bool TestAsyncCompletionOnce() {
    int  calls     = 0;
    int  completed = 0;
    auto host      = std::make_shared<Host>();
    host->read_    = [&](std::string_view) {
        ++calls;
        return ReadResult::Success(Data{});
    };
    host->write_    = [](const Data&) { return std::error_code{}; };
    host->dispatch_ = [](std::function<void()> task) {
        task();
        task();
        return std::make_error_code(std::errc::io_error);
    };
    if (SetHost(host)) {
        return false;
    }
    ReadAsync([&](ReadResult result) { completed += result ? 1 : 100; });
    const auto reset = SetHost(nullptr);
    return !reset && calls == 1 && completed == 1;
}

/**
 * @brief Verify that abandoning a posted task cancels it and unblocks subsequent operations.
 * @return True when the abandoned request completes once and the queue advances.
 */
bool TestAbandonedDispatch() {
    std::function<void()> pending;
    int                   dispatched = 0;
    int                   writes     = 0;
    int                   canceled   = 0;
    bool                  completed  = false;
    auto                  host       = std::make_shared<Host>();
    host->read_                      = [](std::string_view) { return ReadResult::Success(Data{}); };
    host->write_                     = [&](const Data&) {
        ++writes;
        return std::error_code{};
    };
    host->dispatch_ = [&](std::function<void()> task) {
        if (dispatched++ == 0) {
            pending = std::move(task);
        } else {
            task();
        }
        return std::error_code{};
    };
    if (SetHost(host)) {
        return false;
    }
    WriteTextAsync("abandoned", [&](std::error_code error) {
        canceled += error == std::errc::operation_canceled ? 1 : 100;
    });
    WriteTextAsync("next", [&](std::error_code error) { completed = !error; });
    const bool   deferred = pending && !completed && writes == 0;
    std::jthread shutdown([task = std::exchange(pending, {})]() mutable { task = {}; });
    shutdown.join();
    const auto reset = SetHost(nullptr);
    return deferred && !reset && completed && canceled == 1 && writes == 1 && dispatched == 2;
}

/**
 * @brief Check the same error mapping for synchronous and asynchronous provider failures.
 * @return True when neither provider exception escapes and both calls report an error.
 */
bool TestProviderException() {
    auto host    = std::make_shared<Host>();
    host->read_  = [](std::string_view) -> ReadResult { throw std::bad_alloc(); };
    host->write_ = [](const Data&) -> std::error_code {
        throw std::invalid_argument("host error");
    };
    if (SetHost(host)) {
        return false;
    }
    const auto      read  = ReadText();
    const auto      write = WriteText("text");
    std::error_code completion;
    WriteTextAsync("text", [&](std::error_code error) { completion = error; });
    const auto reset = SetHost(nullptr);
    return !reset && !read && read.GetError() == std::errc::not_enough_memory &&
           write == std::errc::io_error && completion == write;
}

/**
 * @brief Verify that buffered native reads can transfer ownership without copying.
 * @return True if the adopted bytes still use the original allocation.
 */
bool TestOwnedBuffer() {
    Data                   data;
    std::vector<std::byte> payload(512 * 1024, std::byte{123});
    const auto*            allocation = payload.data();
    if (data.SetOwned("application/octet-stream", std::move(payload))) {
        return false;
    }
    const auto stored = data.Get("application/octet-stream");
    return stored && stored->data() == allocation && stored->back() == std::byte{123};
}

}  // namespace

/**
 * @brief Run the clipboard unit checks.
 * @return Zero when all checks pass.
 */
int main() {
    if (!TestRepresentations() || !TestValidation() || !TestUnavailableBackend() || !TestHost() ||
        !TestConcurrentHostOperations() || !TestAsyncHost() || !TestAsyncRejected() ||
        !TestAsyncQueue() || !TestParallelSubmissions() || !TestAsyncCompletionOnce() ||
        !TestAbandonedDispatch() || !TestProviderException() || !TestOwnedBuffer()) {
        std::fputs("clipboard tests failed\n", stderr);
        return 1;
    }
    return 0;
}
