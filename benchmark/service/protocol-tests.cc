/**
 * @file protocol-tests.cc
 * @brief Runs protocol-state tests without opening sockets.
 */

#include "protocol-tests.h"

#include <service/service.h>

int main() {
    using namespace XOS::Service;
    using namespace XOS::Service::Tests;
    Check(!ListenResult{}, "an empty listener result is unsuccessful");
    Check(
        !ListenResult{1, 0, std::make_error_code(std::errc::io_error)},
        "a listener carrying an error is unsuccessful");
    Check(ServeHttp({}, {}) == std::errc::invalid_argument, "ServeHttp requires a handler");
    TestDns();
    TestHttp();
    TestWebSocket();
    TestMail();
    TestMqtt();
#ifdef XOS_TEST_SERVICE_SFTP
    TestSftp();
#endif
#ifdef XOS_TEST_SERVICE_SSH
    TestSshKey();
#endif
}
