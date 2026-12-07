/**
 * @file http-get.cc
 * @brief Fetch a URL using the public Net interface.
 */

#include <net/net.h>

#include <chrono>
#include <exception>
#include <iostream>

int main(int argc, char** argv) {
    if (argc != 2) {
        std::cerr << "Usage: net_quickstart <http-or-https-url>\n";
        return 2;
    }
    try {
        Net::Client client;
        const auto response = client.Get(argv[1], {.timeout_ = std::chrono::seconds(5)});
        std::cout << "HTTP " << response.status_ << '\n' << response.body_ << '\n';
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
