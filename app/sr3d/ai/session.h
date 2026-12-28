/**
 * @file session.h
 * @brief Own chat history, service configuration and tool dispatch on the document UI sequence.
 */

#ifndef APP_SR3D_AI_SESSION_H
#define APP_SR3D_AI_SESSION_H

#include "client.h"

namespace XOS::Sr3d::Detail::Ai {

/**
 * @brief A new item or terminal status is available to presentation subscribers.
 */
struct ThreadChanged {
    /**
     * @brief Document-local identity of the changed conversation.
     */
    Id thread_;
};

/**
 * @brief Construct once per document and destroy on its UI thread before releasing the bus.
 * @details Completions use request IDs instead of retaining this session.
 */
class Session final {
public:

    /**
     * @brief Resolve a static string key against the current interface language.
     */
    using Translate = std::string (*)(std::string_view);

    /**
     * @brief Subscribe to completions and create the first draft on the UI thread.
     * @param events Document event bus, borrowed weakly for asynchronous delivery.
     * @param translate Resource lookup valid for the session lifetime.
     */
    Session(const std::shared_ptr<WindowEvents>& events, Translate translate);

    /**
     * @brief Stop every outstanding turn before releasing the transport.
     */
    ~Session();

    /**
     * @brief Access the active conversation on the UI thread.
     * @return Mutable reference valid until history is reordered or evicted.
     */
    [[nodiscard]] Thread& Current() noexcept;

    /**
     * @brief Inspect the bounded conversation history.
     * @return Borrowed collection valid while the session remains alive.
     */
    [[nodiscard]] const std::deque<Thread>& Threads() const noexcept;

    /**
     * @brief Check whether validated connection settings are available.
     * @return True when a bearer credential is present.
     */
    [[nodiscard]] bool Configured() const noexcept;

    /**
     * @brief Read the normalized endpoint for the settings form.
     * @return Borrowed URL valid until reconfiguration.
     */
    [[nodiscard]] std::string_view Address() const noexcept;

    /**
     * @brief Read the active model identifier.
     * @return Borrowed string valid until reconfiguration.
     */
    [[nodiscard]] std::string_view Model() const noexcept;

    /**
     * @brief Read the document permission for model-initiated tools.
     * @return True only after explicit opt-in.
     */
    [[nodiscard]] bool Tools() const noexcept;

    /**
     * @brief Apply settings atomically and invalidate outstanding work if changed.
     * @param settings Editable configuration consumed only after successful validation.
     * @return Empty text on success or a localized error key.
     */
    [[nodiscard]] std::string_view Configure(Connection&& settings);

    /**
     * @brief Stop outstanding work and forget the active credential.
     */
    void Disconnect();

    /**
     * @brief Access the independent settings draft.
     * @return Mutable form state owned by this session.
     */
    [[nodiscard]] Connection& Editor() noexcept;

    /**
     * @brief Activate a fresh draft without evicting an in-flight turn.
     */
    void Start();

    /**
     * @brief Bring a retained conversation forward, ignoring expired identifiers.
     * @param thread Stable identifier of the conversation to select.
     */
    void Resume(Id thread);

    /**
     * @brief Refresh the aggregate data exposed to the local tools.
     * @param objects Number of scene objects.
     * @param selected Number of selected scene objects.
     * @param triangles Triangle count reported by the viewport.
     * @param canOrbit Whether the active editor accepts camera changes.
     */
    void SetScene(std::size_t objects, std::size_t selected, std::size_t triangles, bool canOrbit);

    /**
     * @brief Recognize an exact localized command while offline.
     * @param prompt User-entered message, which may be empty for an image.
     * @return Matching local operation or NONE for free-form input.
     */
    [[nodiscard]] Tool Lookup(std::string_view prompt) const;

    /**
     * @brief Validate a reference image without contacting the service.
     * @param path Selected local path borrowed for validation only.
     */
    void Attach(const std::filesystem::path& path);

    /**
     * @brief Clear the unsent attachment and its validation feedback.
     */
    void RemoveImage();

    /**
     * @brief Start one local operation or remote turn for the current conversation.
     * @param prompt User-entered message, which may be empty for an image.
     * @param local Explicit operation for a suggestion, or NONE for normal input.
     */
    void Submit(std::string_view prompt, Tool local = Tool::NONE);

    /**
     * @brief Stop the active request and mark the turn as interrupted.
     */
    void Interrupt();

    /**
     * @brief Find the localized label for a scene operation.
     * @param tool Operation from the local allowlist.
     * @return Static translation key or an empty view for NONE.
     */
    [[nodiscard]] static std::string_view Caption(Tool tool) noexcept;

private:

    /**
     * @brief Match a completion to the active request before applying text or dispatching tools.
     * @param reply Borrowed completion delivered on the owning UI thread.
     */
    void Receive(const Reply& reply);

    /**
     * @brief Issue the next model request with a fresh correlation ID.
     * @param thread Originating conversation on the document UI thread.
     */
    void Continue(Thread& thread);

    /**
     * @brief Release the original image and publish the final state of a turn.
     * @param thread Originating conversation on the document UI thread.
     * @param status Terminal status to apply to the active turn.
     * @param feedback Optional localized feedback key, empty on success.
     */
    void Finish(Thread& thread, Status status, std::string_view feedback);

    /**
     * @brief Dispatch one document-scoped operation and record its correlated output.
     * @param turn User turn including any correlated tool results.
     * @param tool Operation from the local allowlist.
     * @param call Provider correlation ID, empty for a local action.
     */
    void Execute(Turn& turn, Tool tool, std::string_view call);

    /**
     * @brief Publish a transcript invalidation without transmitting user content.
     * @param thread Originating conversation on the document UI thread.
     */
    void Notify(const Thread& thread) const;

    /**
     * @brief Interrupt all live conversations before changing the connection.
     */
    void CancelAll();

    /**
     * @brief Weak route to the owning document. Delivery ends when the document closes.
     */
    std::weak_ptr<WindowEvents> events_;

    /**
     * @brief UI-thread resource lookup used to localize local actions and feedback.
     */
    Translate translate_;

    /**
     * @brief Applied settings, including the tab-local credential.
     */
    Connection connection_;

    /**
     * @brief Isolated form draft cleared when the settings sheet is dismissed.
     */
    Connection editor_;

    /**
     * @brief Asynchronous transport owned by this document.
     */
    Client client_;

    /**
     * @brief Increasing identity source for threads, turns, items and requests.
     */
    Id sequence_{};

    /**
     * @brief Connection revision used to prevent replay across configuration changes.
     */
    Id generation_{};

    /**
     * @brief Most recently selected conversation first. Empty histories share one initial draft.
     */
    std::deque<Thread> threads_;

    /**
     * @brief Number of objects in the current document snapshot.
     */
    std::size_t objects_{};

    /**
     * @brief Current selection count, without object names or paths.
     */
    std::size_t selected_{};

    /**
     * @brief Triangle count reported by the viewport.
     */
    std::size_t triangles_{};

    /**
     * @brief Whether a camera operation is available in the current editor state.
     */
    bool orbit_{};

    /**
     * @brief Scoped subscription removed before destroying session data.
     */
    Subscriber::Subscription replies_;
};

}

#endif
