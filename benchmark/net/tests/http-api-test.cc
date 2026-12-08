#include "async-callback-test.h"
#include <net/net.h>

#include "http-download-test.h"
#include "../../../components/net/protocol/http/completion.h"
#include "../../../components/net/protocol/ping/pending-ping.h"

#include <atomic>
#include <cstdlib>
#include <iostream>
#include <limits>

namespace {

using namespace Net;
using namespace Net::TestSupport;

template <class Exception, class Operation>
void ExpectJsonError(Operation operation, const char* message) {
    try {
        operation();
    } catch (const Exception&) {
        return;
    }
    throw std::runtime_error(message);
}

void TestJsonValues() {
    static_assert(!std::is_constructible_v<Net::Detail::JsonInitializer, void*>);
    const char* absent = nullptr;
    const auto object = JsonObject({
        {"literal", "text"}, {"view", std::string_view("view text")}, {"absent", absent},
        {"number", std::numeric_limits<std::int64_t>::min()}, {"decimal", 1.25f},
        {"array", JsonArray({7u, "hello", JsonObject({{"nested", true}})})},
    });
    const auto* literal = object.FindScalar<std::string>("literal");
    const auto* view = object.FindScalar<std::string>("view");
    const auto* number = object.FindScalar<std::int64_t>("number");
    const auto* decimal = object.FindScalar<double>("decimal");
    const auto* absentValue = object.Find("absent");
    const auto* arrayValue = object.Find("array");
    const auto* array = arrayValue ? arrayValue->GetArray() : nullptr;
    Expect(literal && *literal == "text" && view && *view == "view text" &&
               absentValue && absentValue->IsNull() && number &&
               *number == std::numeric_limits<std::int64_t>::min() && decimal && *decimal == 1.25 &&
               array && array->size() == 3 && (*array)[0].GetScalar<std::int64_t>() &&
               (*array)[2].FindScalar<bool>("nested") && !object.FindScalar<bool>("literal") &&
               !object.FindScalar<std::string>("missing"), "JSON initializer changed a field type");
    ExpectJsonError<std::invalid_argument>(
        [] { static_cast<void>(JsonObject({{"id", 1}, {"id", 2}})); }, "Duplicate JSON fields were accepted");
    ExpectJsonError<std::out_of_range>(
        [] { static_cast<void>(JsonArray({std::numeric_limits<std::uint64_t>::max()})); },
        "Unsigned JSON integer was silently truncated");
    ExpectJsonError<std::invalid_argument>(
        [] { static_cast<void>(JsonArray({std::numeric_limits<double>::quiet_NaN()})); },
        "A non-finite JSON number was accepted");
}

void TestRequests(std::string_view origin) {
    const ClientOptions defaults{
        .base_url_ = std::string(origin) + "/api",
        .headers_ = {{"X-Default", "client"}},
        .timeout_ = 2s,
    };
    Client api(defaults);
    auto response = api.Get("/inspect?existing=%3B&#fragment?ignored", {
        .headers_ = {{"x-default", "request"}},
        .params_ = {{"q", "\xc3\xa9 +&"}, {"q", "second"}},
    });
    Expect(response.body_ == "/api/inspect?existing=%3B&q=%C3%A9%20%2B%26&q=second" &&
               response.Header("X-Default") == "request", "Query encoding or header override failed");
    auto pending = api.GetAsync("/inspect");
    Expect(Take(pending, "Async GET stalled").Header("X-Default") == "client",
           "A request changed the session defaults");

    auto metadata = api.Head("/inspect");
    Expect(metadata.status_ == 200 && metadata.body_.empty() && !metadata.Header("Content-Length").empty(),
           "HEAD lost metadata or read a body");
    auto head = api.HeadAsync("/method-echo");
    Expect(Take(head, "HEAD stalled").Header("X-Method") == "HEAD", "HEAD method was changed");
    Expect(api.Options("/echo").Header("X-Method") == "OPTIONS", "OPTIONS method was changed");
    auto options = api.OptionsAsync("/echo");
    Expect(Take(options, "OPTIONS stalled").status_ == 200, "OPTIONS failed");
    Expect(api.Delete("/echo").Header("X-Method") == "DELETE", "DELETE method was changed");
    auto removed = api.DeleteAsync("/echo");
    Expect(Take(removed, "DELETE stalled").status_ == 200, "DELETE failed");

    const std::string binary("a\0b", 3);
    auto put = api.Put("/echo", binary);
    Expect(put.Header("X-Method") == "PUT" && put.body_ == binary, "PUT altered the body");
    Expect(api.Patch("/echo", binary).body_ == binary, "PATCH altered the body");
    auto putAsync = api.PutAsync("/echo", std::string(binary));
    Expect(Take(putAsync, "PUT stalled").body_ == binary, "Async PUT lost its copied body");
    auto patchAsync = api.PatchAsync("/echo", std::string(binary));
    Expect(Take(patchAsync, "PATCH stalled").Header("X-Method") == "PATCH", "Async PATCH failed");

    const auto name = std::string("Alice \"名字\"\n");
    auto posted = api.PostJsonAsync("/echo", JsonObject({{"name", name}, {"enabled", true}}));
    auto created = Take(posted, "JSON POST stalled");
    const auto user = created.Json();
    const auto* field = user.FindScalar<std::string>("name");
    Expect(created.Header("X-Type") == "application/json" && field && *field == name,
           "JSON POST did not round-trip escaped text");
    Expect(api.PostJson("/echo", XOS::Common::Value(true)).Json().GetScalar<bool>() != nullptr,
           "Synchronous JSON POST failed");
    Expect(api.PostJson("/echo", {}).body_.empty(), "An empty serialized POST changed behavior");

    const auto putJson = api.PutJson("/echo", R"({"v":1})");
    Expect(putJson.Header("X-Type") == "application/json" && putJson.Header("X-Method") == "PUT",
           "JSON PUT did not use the expected method and content type");
    auto patchJson = api.PatchJsonAsync("/echo", XOS::Common::Value(XOS::Common::Value::Object{}), {
        .headers_ = {{"content-type", "application/merge-patch+json"}},
    });
    auto patch = Take(patchJson, "JSON PATCH stalled");
    Expect(patch.Header("X-Type") == "application/merge-patch+json" && patch.Header("X-Method") == "PATCH",
           "JSON PATCH ignored the caller's content type");
    auto invalidJson = api.PostJsonAsync("/echo", XOS::Common::Value(std::string(1, '\xff')));
    ExpectError([&] { Take(invalidJson, "Invalid JSON did not settle"); }, ErrorKind::INVALID_REQUEST);
    ExpectError([&] { static_cast<void>(response.Json()); }, ErrorKind::INVALID_RESPONSE);

    try {
        static_cast<void>(api.Get("/missing"));
        throw std::runtime_error("A non-2xx response did not report an error");
    } catch (const Error& error) {
        Expect(error.Kind() == ErrorKind::HTTP && error.Status() == 404 && error.GetResponse(),
               "The HTTP error lost its server response");
    }
    const auto missingDelivered = std::make_shared<std::promise<void>>();
    auto missingObserved = missingDelivered->get_future();
    auto missingDispatch = api.GetWithCallback(
        "/missing",
        [missingDelivered](std::optional<Response> result, std::exception_ptr failure) {
            Expect(!result && failure, "HTTP callback omitted the request error");
            try {
                std::rethrow_exception(failure);
            } catch (const Error& error) {
                const auto* failedResponse = error.GetResponse();
                Expect(error.Kind() == ErrorKind::HTTP && error.Status() == 404 &&
                           failedResponse && failedResponse->body_ == "missing",
                       "HTTP callback lost the response attached to the request error");
                missingDelivered->set_value();
            }
        });
    ExpectError([&] { WaitForCallback(missingDispatch); }, ErrorKind::HTTP);
    Expect(missingObserved.wait_for(0s) == std::future_status::ready,
           "HTTP callback did not observe the original response");
    Expect(api.Get("/missing", {.throw_on_http_error_ = false}).status_ == 404,
           "The per-request status policy was ignored");
    Expect(api.Get("/download-empty").status_ == 204, "Empty HTTP success failed");
    auto slow = api.GetAsync("/slow", {.timeout_ = 30ms});
    try {
        static_cast<void>(Take(slow, "The request timed out waiting on the fixture"));
        throw std::runtime_error("The request did not time out");
    } catch (const Error& error) {
        Expect(error.Kind() == ErrorKind::TIMEOUT && !error.Status(), "Timeout has a fake HTTP status");
    }
    StopSource stop;
    auto stopped = api.GetAsync("/slow", {.stop_token_ = stop.get_token()});
    stop.request_stop();
    ExpectError([&] { Take(stopped, "The cancelled request did not settle"); }, ErrorKind::CANCELLED);

    bool called = false;
    auto dispatch = api.PostJsonWithCallbacks("/echo", JsonObject({{"ok", true}}), {
        .on_response_ = [&](const Response& result) {
            const auto body = result.Json();
            const auto* ok = body.FindScalar<bool>("ok");
            called = ok && *ok && api.Get("/inspect").status_ == 200;
        },
    });
    Take(dispatch, "JSON response callback stalled");
    Expect(called, "JSON response callback did not run");
    bool rejectedJson = false;
    auto invalidDispatch = api.PostJsonWithCallbacks("/echo", JsonObject({{"invalid", std::string(1, '\xff')}}), {
        .on_error_ = [&](const Error& error) {
            rejectedJson = error.Kind() == ErrorKind::INVALID_REQUEST && !error.Status();
        },
    });
    ExpectError([&] { Take(invalidDispatch, "Invalid JSON callback stalled"); }, ErrorKind::INVALID_REQUEST);
    Expect(rejectedJson, "Invalid JSON did not reach the error callback");

#ifdef NXR_NET_NATIVE_DOWNLOADS
    constexpr std::string_view loopback = "http://127.0.0.1";
    if (origin.starts_with("http://127.0.0.1:")) {
        const auto alternate = std::string("http://localhost") + std::string(origin.substr(loopback.size()));
        ExpectError([&] {
            static_cast<void>(api.PostJson("/redirect-upload", "{}", {
                .headers_ = {{"X-Redirect-Target", alternate + "/api/echo"}},
                .allow_cross_origin_redirects_ = true,
            }));
        }, ErrorKind::TRANSPORT);
    }
#endif
}

void TestUploadLimits(std::string_view origin) {
    const auto base = std::string(origin) + "/api";
    Client monitor({.base_url_ = base, .timeout_ = 2s});
    Client serial({.base_url_ = base, .timeout_ = 4s, .max_concurrent_requests_ = 1,
                   .max_pending_request_body_bytes_ = 3, .max_request_body_bytes_ = 4});
    StopSource stop;
    auto active = serial.GetAsync("/queue-blocker", {.stop_token_ = stop.get_token()});
    Expect(monitor.Get("/queue-ready").status_ == 200, "The upload queue fixture did not start");
    auto waiting = serial.PutAsync("/echo", "abc");
    auto rejected = serial.PatchAsync("/echo", "a");
    ExpectError([&] { Take(rejected, "Queued upload limit did not settle"); }, ErrorKind::BACKPRESSURE);
    ExpectError([&] { static_cast<void>(serial.Put("/echo", "12345")); }, ErrorKind::INVALID_REQUEST);
    stop.request_stop();
    ExpectError([&] { Take(active, "Active request cancellation did not settle"); }, ErrorKind::CANCELLED);
    Expect(Take(waiting, "An admitted upload was blocked").body_ == "abc",
           "The admitted upload was lost after cancellation");
    Expect(monitor.Get("/queue-release").status_ == 200, "The upload queue fixture did not release");
}

/**
 * @brief Verify ping outcomes, callback affinity, and cancellation against the loopback fixture.
 * @param origin Origin of the HTTP fixture.
 */
void TestConnectivity(std::string_view origin) {
    const std::string base = std::string(origin) + "/api";
    PingClient ping;
    auto batch = ping.PingAll({base + "/parallel-first", base + "/parallel-second", base + "/missing"});
    Expect(batch.size() == 3 && batch[0].http_status_ == 200 && batch[1].http_status_ == 200 &&
               batch[2].IsReachable() && batch[2].http_status_ == 404,
           "Parallel ping did not start both requests or lost their order");
    Expect(ping.Ping(base + "/download-redirect").http_status_ == 302, "Ping followed a redirect");
    Expect(ping.Ping(base + "/slow", 50ms).status_ == PingStatus::TIMEOUT, "Ping ignored its timeout");
    Expect(ping.Ping("ftp://127.0.0.1").status_ == PingStatus::INVALID_TARGET &&
               ping.Ping(base, 0ms).status_ == PingStatus::INVALID_TARGET,
           "Ping accepted an invalid URL scheme or timeout");

    for (const auto& ip : ping.PingAll({"127.0.0.1", "::1"})) {
        if (std::getenv("NET_REQUIRE_ICMP") || ip.status_ != PingStatus::UNAVAILABLE) {
            Expect(ip.IsReachable() && ip.http_status_ == 0, "Loopback ICMP ping failed");
        }
    }
    if (std::getenv("NET_REQUIRE_ICMP")) {
        const std::vector<std::string_view> targets(64, "127.0.0.1");
        auto requests = ping.PingAllAsync(targets, 3s);
        for (auto& request : requests) {
            Expect(Take(request, "Concurrent ICMP ping did not settle").IsReachable(),
                   "Concurrent ICMP ping rejected an Echo");
        }
    }

    std::thread::id dispatcher;
    Client http;
    auto httpCallback = http.GetWithCallbacks(base + "/inspect", {
        .on_response_ = [&](const Response&) { dispatcher = std::this_thread::get_id(); },
    });
    Take(httpCallback, "HTTP callback did not report its thread");
    Expect(dispatcher != std::this_thread::get_id(), "HTTP used the submitting thread");
    std::array<int, 3> deliveries{};
    auto callbacks = ping.PingAllAsync({base + "/inspect", base + "/missing", "127.0.0.1"},
        [&](std::size_t index, PingResult result) {
            Expect(std::this_thread::get_id() == dispatcher, "Ping and HTTP used different callback threads");
            if (index < 2) {
                Expect(result.IsReachable() && result.http_status_ == (index == 0 ? 200 : 404),
                       "Ping callback lost its input index or HTTP result");
            }
            ++deliveries.at(index);
        });
    for (auto& delivery : callbacks) {
        Take(delivery, "Ping callback did not run");
    }
    Expect(deliveries == std::array{1, 1, 1}, "Ping callback did not run once per target");

    auto threw = ping.PingAsync(base + "/inspect", [](PingResult) {
        throw std::logic_error("Ping callback exception");
    });
    ExpectJsonError<std::logic_error>([&] { Take(threw, "Throwing ping callback did not settle"); },
                                      "Ping callback exception did not reach the future");

    auto pending = ping.PingAllAsync({base + "/ping-blocked", base + "/ping-blocked"}, 10s);
    Expect(ping.Ping(base + "/ping-ready", 3s).http_status_ == 200, "Ping cancellation fixture did not start");
    ping.Close();
    ping.Close();
    for (auto& probe : pending) {
        Expect(Take(probe, "Close did not settle a queued ping").status_ == PingStatus::CANCELLED,
               "Close did not cancel a pending ping");
    }
    Expect(ping.Ping(base).status_ == PingStatus::CANCELLED, "Closed client accepted a new ping");
    auto closed = ping.PingAsync(base, [dispatcher](PingResult result) {
        Expect(std::this_thread::get_id() == dispatcher && result.status_ == PingStatus::CANCELLED,
               "Cancellation callback did not use the shared thread");
    });
    Take(closed, "Closed ping client did not deliver cancellation");
    Expect(PingClient{}.Ping(base + "/ping-release").IsReachable(), "Ping cancellation fixture did not release");

    std::future<PingResult> abandoned;
    {
        PingClient temporary;
        abandoned = temporary.PingAsync(base + "/slow", 10s);
    }
    Expect(Take(abandoned, "Destroyed client left a pending ping").status_ == PingStatus::CANCELLED,
           "Destruction did not cancel a pending ping");
}

/**
 * @brief Bound Ping submissions while the shared callback dispatcher is occupied.
 */
void TestPingCallbackBackpressure() {
    constexpr std::size_t kAdmissionLimit = 8192;
    PingClient            ping;
    std::promise<void>    release;
    auto                  held = ping.PingAsync(
        "unsupported://hold", [gate = release.get_future().share()](PingResult) { gate.wait(); });

    // This batch cannot fit alongside the held callback. Reject it before publishing any result.
    const std::vector<std::string_view> targets(kAdmissionLimit, "unsupported://probe");
    const auto                          delivered = std::make_shared<std::atomic<std::size_t>>(0);
    bool                                rejected  = false;
    try {
        static_cast<void>(
            ping.PingAllAsync(targets, [delivered](std::size_t, PingResult) { ++*delivered; }));
    } catch (const Error& error) {
        rejected = error.Kind() == ErrorKind::BACKPRESSURE;
    }
    release.set_value();
    Take(held, "Held Ping callback did not finish");
    Expect(rejected && delivered->load() == 0, "A saturated Ping callback batch was admitted");

    auto recovery =
        ping.PingAllAsync(targets, [delivered](std::size_t, PingResult) { ++*delivered; });
    Take(recovery.back(), "Ping callback capacity did not recover");
    Expect(delivered->load() == targets.size(), "Ping lost callbacks after capacity recovered");
}

/**
 * @brief Verify that transport ownership cannot keep completed Ping captures alive.
 */
void TestPingCallbackOwnership() {
    using Net::Detail::PendingPing;
    const auto dispatcher = std::make_shared<std::promise<std::thread::id>>();
    auto       expected   = dispatcher->get_future();
    auto       marker = PingClient{}.PingAsync("unsupported://marker", [dispatcher](PingResult) {
        dispatcher->set_value(std::this_thread::get_id());
    });
    Take(marker, "Ping callback thread marker did not settle");
    const auto dispatcherThread = Take(expected, "Ping callback thread was not recorded");

    for (const bool failed : {false, true}) {
        const auto retired  = std::make_shared<std::promise<std::thread::id>>();
        auto       thread   = retired->get_future();
        auto       owner    = std::shared_ptr<int>(new int{}, [retired](int* value) {
            delete value;
            retired->set_value(std::this_thread::get_id());
        });
        const auto delivery = std::make_shared<PendingPing::Delivery>(
            [owner = std::move(owner)](PingResult) { static_cast<void>(owner); },
            PendingPing::Delivery::Reserve(1));
        auto        result = delivery->promise_.get_future();
        PendingPing pending({}, delivery);
        if (failed) {
            pending.Fail(std::make_exception_ptr(std::logic_error("Probe setup failed")));
            ExpectJsonError<std::logic_error>(
                [&] { Take(result, "Failed Ping did not settle"); },
                "Failed Ping lost its exception");
        } else {
            pending.Complete(PingStatus::REACHABLE);
            Take(result, "Ping callback did not finish");
        }
        Expect(
            thread.wait_for(1s) == std::future_status::ready,
            "Completed Ping retained application state while owned by the transport");
        Expect(
            thread.get() == dispatcherThread, "Ping retired application state on the wrong thread");
    }
}

/**
 * @brief Confirm that finished HTTP dispatch returns its slot before publishing completion.
 */
void TestHttpCallbackAdmissionRecovery() {
    constexpr std::size_t                                     kAdmissionLimit = 8192;
    std::vector<std::shared_ptr<Net::Detail::HttpCompletion>> admitted;
    admitted.reserve(kAdmissionLimit);
    auto completed = std::make_shared<Net::Detail::HttpCompletion>(
        RequestCallbacks{.on_response_ = [](const Response&) {}});
    for (std::size_t index = 1; index < kAdmissionLimit; ++index) {
        admitted.push_back(std::make_shared<Net::Detail::HttpCompletion>(RequestCallbacks{}));
    }
    auto ready = completed->GetFuture();
    completed->Complete(Response{});
    Take(ready, "HTTP callback did not complete");

    // A reactor can still own the completed operation when its waiter submits another one.
    auto replacement = std::make_shared<Net::Detail::HttpCompletion>(
        RequestCallbacks{.on_error_ = [](const Error&) {}});
    auto finished = replacement->GetFuture();
    replacement->Fail(std::make_exception_ptr(Error(ErrorKind::CANCELLED, "Test cancellation")));
    ExpectError(
        [&] { Take(finished, "Replacement HTTP error callback did not complete"); },
        ErrorKind::CANCELLED);

    auto withoutHandler = std::make_shared<Net::Detail::HttpCompletion>(RequestCallbacks{});
    auto noDispatch     = withoutHandler->GetFuture();
    withoutHandler->Complete(Response{});
    Take(noDispatch, "HTTP completion without a handler did not settle");
    static_cast<void>(std::make_shared<Net::Detail::HttpCompletion>(RequestCallbacks{}));
}

}  // namespace

int main(int argc, char** argv) {
    if (argc != 3 && argc != 5) {
        std::cerr << "Usage: net_http_api_test ORIGIN SCRATCH_PATH [TLS_PORT_OR_URL CA_FILE]\n";
        return 2;
    }
    try {
        TestJsonValues();
        TestRequests(argv[1]);
        Net::Client callbackClient;
        const auto callbackUrl = std::string(argv[1]) + "/api/inspect";
        Expect(Net::TestSupport::CallbackResult<Net::Response>([&](auto callback) {
                   return callbackClient.GetWithCallback(callbackUrl, std::move(callback));
               }).status_ == 200, "HTTP callback lost its response");
        Net::PingClient callbackPing;
        Expect(Net::TestSupport::CallbackResult<Net::PingResult>([&](auto callback) {
                   return callbackPing.PingWithCallback(callbackUrl, std::move(callback));
               }).IsReachable(), "Ping callback lost its status");
        TestUploadLimits(argv[1]);
        TestConnectivity(argv[1]);
        TestPingCallbackBackpressure();
        TestPingCallbackOwnership();
        TestHttpCallbackAdmissionRecovery();
        if (argc == 5) {
            const std::string_view endpoint = argv[3];
            const auto origin = endpoint.starts_with("https://") ? std::string(endpoint)
                                                                  : "https://localhost:" + std::string(endpoint);
            auto deferredTrust = XOS::Common::TemporaryDirectory::Create();
            Expect(static_cast<bool>(deferredTrust), "Could not create a deferred trust fixture directory");
            const auto deferredCa = deferredTrust.GetValue().Path() / "ca.pem";
            Net::PingClient lazy(deferredCa);
            const auto loopback = lazy.Ping("127.0.0.1");
            if (std::getenv("NET_REQUIRE_ICMP") || loopback.status_ != Net::PingStatus::UNAVAILABLE) {
                Expect(loopback.IsReachable(), "An IP ping could not run without its HTTPS CA file");
            }
            Expect(!lazy.Ping(origin + "/api/inspect").IsReachable(),
                   "HTTPS ping succeeded before its configured CA file existed");
            std::filesystem::copy_file(argv[4], deferredCa);
            Expect(lazy.Ping(origin + "/api/inspect").IsReachable(),
                   "HTTPS ping did not recover after its CA file became available");

            Net::Client tls({.base_url_ = origin + "/api", .ca_file_ = argv[4]});
            auto response = tls.PostJson("/echo", R"({"authenticated":true})");
            const auto body = response.Json();
            Expect(body.Find("authenticated") != nullptr, "HTTPS JSON echo failed");
            Net::PingClient ping(argv[4]);
            const auto check = ping.Ping(origin + "/api/inspect");
            Expect(check.IsReachable() && check.http_status_ == 200, "Trusted HTTPS ping failed");
            Expect(!Net::PingClient{}.Ping(origin + "/api/inspect").IsReachable(),
                   "HTTPS ping accepted an untrusted certificate");

            auto directory = XOS::Common::TemporaryDirectory::Create();
            Expect(static_cast<bool>(directory), "Could not create a TLS fixture directory");
            const auto trustFile = directory.GetValue().Path() / u8"\u4fe1\u4efb\u6839-\U0001f512.pem";
            std::filesystem::copy_file(argv[4], trustFile);
            Net::Client unicodePath({.base_url_ = origin + "/api", .ca_file_ = trustFile});
            Expect(unicodePath.Get("/inspect").status_ == 200, "HTTPS rejected a Unicode CA file path");
        }
        std::cout << "HTTP request API tests passed\n";
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
