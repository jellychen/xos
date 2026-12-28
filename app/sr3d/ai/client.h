/**
 * @file client.h
 * @brief HTTP transport isolated from presentation, keeping credentials out of messages.
 */

#ifndef APP_SR3D_AI_CLIENT_H
#define APP_SR3D_AI_CLIENT_H

#include "connection.h"
#include "reply.h"
#include "thread.h"
#include "app/sr3d/event/window.h"
#include "common/types/value.h"

namespace Net {
class Client;
}

namespace XOS::Sr3d::Detail::Ai {

/**
 * @brief One network client per configured document. No callback owns a view or a session.
 */
class Client final {
public:

    /**
     * @brief Bind delivery to one document without opening a connection.
     * @param events Document event bus, borrowed weakly for asynchronous delivery.
     */
    explicit Client(std::weak_ptr<WindowEvents> events);

    /**
     * @brief Release the HTTP client after outstanding turns have been stopped.
     */
    ~Client();

    /**
     * @brief Queue a cancellable request and return results to the UI sequence.
     * @param options Validated endpoint, model and permissions for this request.
     * @param thread Originating conversation on the document UI thread.
     * @return False if submission failed synchronously.
     */
    [[nodiscard]] bool Send(const Connection& options, const Thread& thread);

    /**
     * @brief Construct bounded context in the configured protocol.
     * @param options Validated endpoint, model and permissions for this request.
     * @param thread Originating conversation on the document UI thread.
     * @return Owned JSON request without credentials or local paths.
     */
    [[nodiscard]] static Common::Value Encode(const Connection& options, const Thread& thread);

    /**
     * @brief Decode one non-streaming completion and validate requested actions.
     * @param body Parsed JSON owned by the network completion.
     * @param responses True for Responses, false for Chat Completions.
     * @param reply Completion to populate with validated text, call metadata or an error key.
     */
    static void Decode(const Common::Value& body, bool responses, Reply& reply);

private:

    /**
     * @brief Weak route to the owning document. Delivery ends when the document closes.
     */
    std::weak_ptr<WindowEvents> events_;

    /**
     * @brief Lazily initialized client reused across requests in this document.
     */
    std::unique_ptr<Net::Client> http_;
};

}

#endif
