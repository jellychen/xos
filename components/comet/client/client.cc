/**
 * @file client.cc
 * @brief Forwards the public client API to its shared worker.
 */

#include "client.h"
#include "../engine.h"

namespace XOS::Comet {

/**
 * @brief Configure a client worker.
 * @param options Connection settings.
 * @param events Observer.
 */
Client::Client(const ClientOptions& options, const EventHandler& events)
    : engine_(std::make_shared<Detail::Engine>(options, events)) {
}

/**
 * @brief Stop and drain the client worker.
 */
Client::~Client() {
    engine_->Join();
}

/**
 * @brief Begin asynchronous dialing.
 * @return Immediate worker status.
 */
std::error_code Client::Start() {
    return engine_->Start();
}

/**
 * @brief Request asynchronous client shutdown.
 */
void Client::Stop() noexcept {
    engine_->Stop();
}

/**
 * @brief Query the endpoint lifecycle.
 * @return Atomic worker state.
 */
State Client::GetState() const noexcept {
    return engine_->GetState();
}

/**
 * @brief Request an authenticated HELLO probe.
 * @return Immediate submission status.
 */
std::error_code Client::SendHello() {
    return engine_->SendHello();
}

}  // namespace XOS::Comet
