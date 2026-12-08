/**
 * @file protocol-tests.cc
 * @brief Runs protocol-state tests without opening sockets.
 */

#include "protocol-tests.h"

int main() {
    using namespace XOS::Service::Tests;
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
