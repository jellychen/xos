#include <net/net.h>

#include <chrono>
#include <exception>
#include <iostream>
#include <string>

using namespace std::chrono_literals;

int main(int argc, char** argv) {
    if (argc != 2) {
        std::cerr << "Usage: net_json_quickstart <http-or-https-base-url>\n";
        return 2;
    }
    try {
        Net::Client api({.base_url_ = argv[1], .timeout_ = 5s});
        const std::string name = "Ada";
        auto request = api.PostJsonAsync("/users", Net::JsonObject({{"name", name}}));
        const auto response = request.get();
        const auto data = response.Json();
        const auto* createdName = data.FindScalar<std::string>("name");
        if (!createdName) {
            std::cerr << "The response is missing a name\n";
            return 1;
        }
        std::cout << "HTTP " << response.status_ << '\n' << *createdName << '\n';
    } catch (const Net::Error& error) {
        if (const auto status = error.Status()) {
            std::cerr << "HTTP " << *status << '\n';
        } else {
            std::cerr << error.what() << '\n';
        }
        return 1;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
