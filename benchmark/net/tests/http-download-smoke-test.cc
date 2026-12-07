#include "../../../components/net/net.h"
#include "http-download-test.h"

#include <iostream>

int main(int argc, char** argv) {
    using namespace Net;
    using namespace Net::TestSupport;

    try {
        if (argc != 3 && argc != 5) {
            return 2;
        }
        const std::string http = argv[1];
        HttpDownloader client({.base_url_ = http + "/api"});
        TestHttpDownloads({.base_url_ = http + "/api"}, true);
        auto query = client.DownloadToMemoryAsync(
            "/inspect?start=1", {.params_ = {{"name +", "one&two"}, {"name +", ""}}});
        Expect(Take(query, "query download stalled").body_ ==
                   "/api/inspect?start=1&name%20%2B=one%26two&name%20%2B=",
               "HTTP download changed query parameters");
        auto sameOrigin = client.DownloadToMemoryAsync(
            "/redirect-to", {.headers_ = {{"X-Redirect-Target", "./inspect"},
                                         {"X-Default", "keep on same origin"}}});
        Expect(Take(sameOrigin, "same-origin redirect stalled").Header("X-Default") ==
                   "keep on same origin",
               "same-origin redirect lost caller headers");

        if (argc == 5) {
            const std::string endpoint = argv[3];
            const bool explicitOrigin = endpoint.starts_with("https://");
            const auto tls = explicitOrigin ? endpoint : "https://localhost:" + endpoint;
            const ClientOptions trusted{.base_url_ = tls + "/api", .ca_file_ = argv[4]};
            TestHttpDownloads(trusted);
            HttpDownloader secure(trusted);
            auto untrusted = client.DownloadToMemoryAsync(tls + "/api/download-binary");
            ExpectError([&] { Take(untrusted, "untrusted HTTPS stalled"); }, ErrorKind::TRANSPORT);
            if (!explicitOrigin) {
                auto wrongHost = secure.DownloadToMemoryAsync(
                    "https://127.0.0.1:" + endpoint + "/api/download-binary");
                ExpectError([&] { Take(wrongHost, "wrong certificate host stalled"); }, ErrorKind::TRANSPORT);
            }

            RequestOptions redirect{.headers_ = {{"X-Redirect-Target", tls + "/api/inspect"},
                                                {"X-Default", "must not cross origins"}}};
            auto denied = client.DownloadToMemoryAsync("/redirect-to", redirect);
            ExpectError([&] { Take(denied, "cross-origin redirect stalled"); }, ErrorKind::TRANSPORT);
            redirect.allow_cross_origin_redirects_ = true;
            HttpDownloader mixed({.base_url_ = http + "/api", .ca_file_ = argv[4]});
            auto allowed = mixed.DownloadToMemoryAsync("/redirect-to", redirect);
            Expect(Take(allowed, "allowed HTTPS redirect stalled").Header("X-Default").empty(),
                   "cross-origin redirect retained caller headers");
            redirect.headers_.front().second = http + "/api/inspect";
            auto downgrade = secure.DownloadToMemoryAsync("/redirect-to", redirect);
            ExpectError([&] { Take(downgrade, "redirect downgrade stalled"); }, ErrorKind::TRANSPORT);
            redirect.headers_.front().second = tls + "/api/download-relay?" + http + "/api/download-binary";
            auto chainedDowngrade = mixed.DownloadToMemoryAsync("/redirect-to", redirect);
            ExpectError(
                [&] { Take(chainedDowngrade, "redirect chain stalled"); }, ErrorKind::TRANSPORT);
        }
        std::cout << "Net HTTP download tests passed\n";
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
