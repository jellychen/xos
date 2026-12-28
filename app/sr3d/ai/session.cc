/**
 * @file session.cc
 * @brief Coordinate bounded threads and issue only named, document-scoped tool events.
 */

#include "session.h"
#include "../event/action.h"
#include "../event/camera.h"
#include "common/json/codec.h"
#include "net/protocol/http/json.h"

#include <algorithm>
#include <iterator>
#include <utility>

namespace XOS::Sr3d::Detail::Ai {
namespace {

/**
 * @brief Bound conversations per tab, turns per conversation and tool calls per turn.
 */
constexpr std::size_t kThreadLimit = 12;
constexpr std::size_t kTurnLimit   = 64;
constexpr std::size_t kToolLimit   = 3;

/**
 * @brief Use the same thousands separator as the viewport.
 * @param count Object or triangle count.
 * @return Display text only, never part of a tool payload.
 */
std::string Count(std::size_t count) {
    /*
     * Insert grouping separators from the end so earlier byte offsets remain valid.
     */
    auto value = std::to_string(count);
    for (auto i = value.size(); i > 3; i -= 3) {
        value.insert(i - 3, 1, ',');
    }
    return value;
}

}

/**
 * @brief Subscribe to completions and create the first draft on the UI thread.
 * @param events Document event bus, borrowed weakly for asynchronous delivery.
 * @param translate Resource lookup valid for the session lifetime.
 */
Session::Session(const std::shared_ptr<WindowEvents>& events, Translate translate)
    : events_(events), translate_(translate), client_(events) {
    replies_ = events->Subscribe<Reply>([this](const Reply& reply) { Receive(reply); });
    Start();
}

/**
 * @brief Stop every outstanding turn before releasing the transport.
 */
Session::~Session() {
    for (auto& thread : threads_) {
        thread.stop_.request_stop();
    }
}

/**
 * @brief Access the active conversation on the UI thread.
 * @return Mutable reference valid until history is reordered or evicted.
 */
Thread& Session::Current() noexcept {
    return threads_.front();
}

/**
 * @brief Inspect the bounded conversation history.
 * @return Borrowed collection valid while the session remains alive.
 */
const std::deque<Thread>& Session::Threads() const noexcept {
    return threads_;
}

/**
 * @brief Check whether validated connection settings are available.
 * @return True when a bearer credential is present.
 */
bool Session::Configured() const noexcept {
    return !connection_.token_.empty();
}

/**
 * @brief Read the normalized endpoint for the settings form.
 * @return Borrowed URL valid until reconfiguration.
 */
std::string_view Session::Address() const noexcept {
    return connection_.url_;
}

/**
 * @brief Read the active model identifier.
 * @return Borrowed string valid until reconfiguration.
 */
std::string_view Session::Model() const noexcept {
    return connection_.model_;
}

/**
 * @brief Read the document permission for model-initiated tools.
 * @return True only after explicit opt-in.
 */
bool Session::Tools() const noexcept {
    return connection_.tools_;
}

/**
 * @brief Apply settings atomically and invalidate outstanding work if changed.
 * @param settings Editable configuration consumed only after successful validation.
 * @return Empty text on success or a localized error key.
 */
std::string_view Session::Configure(Connection&& settings) {
    if (auto error = settings.Validate(connection_); !error.empty()) {
        return error;
    }
    if (settings.url_ != connection_.url_ || settings.token_ != connection_.token_ ||
        settings.model_ != connection_.model_ || settings.tools_ != connection_.tools_) {
        CancelAll();
        ++generation_;
        connection_ = std::move(settings);
    }
    return {};
}

/**
 * @brief Access the independent settings draft.
 * @return Mutable form state owned by this session.
 */
Connection& Session::Editor() noexcept {
    return editor_;
}

/**
 * @brief Stop outstanding work and forget the active credential.
 */
void Session::Disconnect() {
    CancelAll();
    ++generation_;
    connection_ = {};
    editor_     = {};
}

/**
 * @brief Activate a fresh draft without evicting an in-flight turn.
 */
void Session::Start() {
    if (!threads_.empty() && Current().Empty()) {
        return;
    }

    /*
     * Search from the least recent entry and leave outstanding requests intact.
     */
    if (threads_.size() == kThreadLimit) {
        auto last = std::find_if(threads_.rbegin(), threads_.rend(), [](const Thread& thread) {
            return !thread.Busy();
        });
        if (last == threads_.rend()) {
            return;
        }
        threads_.erase(std::prev(last.base()));
    }
    threads_.emplace_front().id_ = ++sequence_;
}

/**
 * @brief Bring a retained conversation forward, ignoring expired identifiers.
 * @param thread Stable identifier of the conversation to select.
 */
void Session::Resume(Id thread) {
    /*
     * Rotate the chosen thread to the front without dropping other active requests.
     */
    auto target = std::ranges::find(threads_, thread, &Thread::id_);
    if (target != threads_.end() && target != threads_.begin()) {
        std::rotate(threads_.begin(), target, std::next(target));
        if (threads_[1].Empty()) {
            threads_.erase(threads_.begin() + 1);
        }
    }
}

/**
 * @brief Refresh the aggregate data exposed to the local tools.
 * @param objects Number of scene objects.
 * @param selected Number of selected scene objects.
 * @param triangles Triangle count reported by the viewport.
 * @param canOrbit Whether the active editor accepts camera changes.
 */
void Session::SetScene(
    std::size_t objects,
    std::size_t selected,
    std::size_t triangles,
    bool        canOrbit) {
    objects_   = objects;
    selected_  = selected;
    triangles_ = triangles;
    orbit_     = canOrbit;
}

/**
 * @brief Find the localized label for a scene operation.
 * @param tool Operation from the local allowlist.
 * @return Static translation key or an empty view for NONE.
 */
std::string_view Session::Caption(Tool tool) noexcept {
    switch (tool) {
    case Tool::STATS: return "@aiStats";
    case Tool::FRAME: return "@frameAll";
    case Tool::RESET: return "@resetCamera";
    default:          return {};
    }
}

/**
 * @brief Recognize an exact localized command while offline.
 * @param prompt User-entered message, which may be empty for an image.
 * @return Matching local operation or NONE for free-form input.
 */
Tool Session::Lookup(std::string_view prompt) const {
    for (const auto candidate : {Tool::STATS, Tool::FRAME, Tool::RESET}) {
        if (prompt == translate_(Caption(candidate))) {
            return candidate;
        }
    }
    return Tool::NONE;
}

/**
 * @brief Validate a reference image without contacting the service.
 * @param path Selected local path borrowed for validation only.
 */
void Session::Attach(const std::filesystem::path& path) {
    /*
     * The picker may replace a reference, but never expose unvalidated bytes.
     */
    auto& thread = Current();
    auto  image  = Attachment::Read(path);
    if (!image) {
        thread.image_.reset();
        thread.image_error_ = "@aiImageError";
        return;
    }
    thread.image_       = std::move(image);
    thread.image_error_ = {};
}

/**
 * @brief Clear the unsent attachment and its validation feedback.
 */
void Session::RemoveImage() {
    Current().image_.reset();
    Current().image_error_ = {};
}

/**
 * @brief Start one local operation or remote turn for the current conversation.
 * @param prompt User-entered message, which may be empty for an image.
 * @param local Explicit operation for a suggestion, or NONE for normal input.
 */
void Session::Submit(std::string_view prompt, Tool local) {
    /*
     * Local suggestions can coexist with an unsent image and draft.
     */
    auto&      thread = Current();
    const auto text   = Trim(prompt);
    if (thread.Busy() || (text.empty() && !thread.image_) ||
        (local == Tool::NONE && !thread.image_error_.empty())) {
        return;
    }
    if (!Configured() && local == Tool::NONE) {
        local = thread.image_ ? Tool::NONE : Lookup(text);
        if (local == Tool::NONE) {
            return;
        }
    }
    if (thread.turns_.size() >= kTurnLimit) {
        thread.turns_.pop_front();
    }

    /*
     * Allocate the turn only after validation so incomplete drafts stay editable.
     */
    auto& turn = thread.turns_.emplace_back();
    turn.id_   = ++sequence_;
    turn.items_.push_back({++sequence_, Kind::USER_MESSAGE, Status::COMPLETED, text});
    if (local != Tool::NONE) {
        Execute(turn, local, {});
        Finish(thread, Status::COMPLETED, {});
    } else {
        turn.items_.front().image_ = std::exchange(thread.image_, std::nullopt);
        thread.image_error_        = {};
        turn.generation_           = generation_;
        thread.stop_               = Common::StopSource{};
        Continue(thread);
    }
}

/**
 * @brief Issue the next model request with a fresh correlation ID.
 * @param thread Originating conversation on the document UI thread.
 */
void Session::Continue(Thread& thread) {
    thread.request_ = ++sequence_;
    if (!client_.Send(connection_, thread)) {
        Finish(thread, Status::FAILED, "@aiNetworkError");
        return;
    }
    Notify(thread);
}

/**
 * @brief Stop the active request and mark the turn as interrupted.
 */
void Session::Interrupt() {
    if (Current().Busy()) {
        Current().stop_.request_stop();
        Finish(Current(), Status::INTERRUPTED, "@aiInterrupted");
    }
}

/**
 * @brief Interrupt all live conversations before changing the connection.
 */
void Session::CancelAll() {
    for (auto& thread : threads_) {
        if (thread.Busy()) {
            thread.stop_.request_stop();
            Finish(thread, Status::INTERRUPTED, "@aiInterrupted");
        }
    }
}

/**
 * @brief Match a completion to the active request before applying text or dispatching tools.
 * @param reply Borrowed completion delivered on the owning UI thread.
 */
void Session::Receive(const Reply& reply) {
    /*
     * All three identities must still match after navigation, interruption or reconfiguration.
     */
    auto target = std::ranges::find(threads_, reply.thread_, &Thread::id_);
    if (target == threads_.end() || !target->Busy() || target->request_ != reply.request_ ||
        target->turns_.back().id_ != reply.turn_) {
        return;
    }
    auto& turn = target->turns_.back();
    if (!reply.error_.empty()) {
        Finish(*target, Status::FAILED, reply.error_);
        return;
    }
    if (!reply.text_.empty()) {
        turn.items_.push_back({++sequence_, Kind::AGENT_MESSAGE, Status::COMPLETED, reply.text_});
    }
    if (reply.tool_ == Tool::NONE) {
        Finish(*target, Status::COMPLETED, {});
        return;
    }

    /*
     * Bound the number of follow-ups and prevent replay of an already executed call.
     */
    const auto calls     = std::ranges::count(turn.items_, Kind::TOOL_CALL, &Item::kind_);
    const bool duplicate = std::ranges::any_of(turn.items_, [&](const Item& item) {
        return item.kind_ == Kind::TOOL_CALL && item.call_id_ == reply.call_id_;
    });
    if (!Tools() || duplicate || calls >= kToolLimit || target != threads_.begin()) {
        Finish(*target, Status::FAILED, "@aiToolError");
        return;
    }
    Execute(turn, reply.tool_, reply.call_id_);
    Continue(*target);
}

/**
 * @brief Dispatch one document-scoped operation and record its correlated output.
 * @param turn User turn including any correlated tool results.
 * @param tool Operation from the local allowlist.
 * @param call Provider correlation ID, empty for a local action.
 */
void Session::Execute(Turn& turn, Tool tool, std::string_view call) {
    /*
     * Correlate the display label and machine output without exposing UI text to the provider.
     */
    const auto events = events_.lock();
    const auto label  = translate_(Caption(tool));
    const auto id     = std::string(call);
    turn.items_.push_back({++sequence_, Kind::TOOL_CALL, Status::COMPLETED, label, tool, id});
    Item result{++sequence_, Kind::TOOL_RESULT, Status::COMPLETED, {}, tool, id};
    if (tool == Tool::STATS) {
        result.text_ = translate_("@aiObjects") + " " + Count(objects_) + "   ·   " +
                       translate_("@aiSelected") + " " + Count(selected_) + "\n" +
                       translate_("@triangles") + " " + Count(triangles_);
        auto payload = Common::WriteJson(Net::JsonObject({
            {  "objects",   objects_},
            { "selected",  selected_},
            {"triangles", triangles_}
        }));
        if (payload) {
            result.output_ = std::move(payload).GetValue();
        }
    } else if (!events || !orbit_ || (tool == Tool::FRAME && objects_ == 0)) {
        result.text_   = translate_("@aiUnavailable");
        result.output_ = R"({"available":false})";
    } else {
        if (tool == Tool::FRAME) {
            ActionPublisher(events)(Command::VIEW_FRAME, 1);
        } else if (tool == Tool::RESET) {
            events->Publish(CameraEdit{CameraEdit::Kind::RESET});
        }
        result.text_   = translate_("@aiLocal") + "  ·  " + label;
        result.output_ = R"({"dispatched":true})";
    }
    turn.items_.push_back(std::move(result));
}

/**
 * @brief Release the original image and publish the final state of a turn.
 * @param thread Originating conversation on the document UI thread.
 * @param status Terminal status to apply to the active turn.
 * @param feedback Optional localized feedback key, empty on success.
 */
void Session::Finish(Thread& thread, Status status, std::string_view feedback) {
    /*
     * The transcript keeps only a small preview once the final request has returned.
     */
    auto& turn   = thread.turns_.back();
    turn.status_ = status;
    if (auto& image = turn.items_.front().image_) {
        std::vector<std::uint8_t>().swap(image->bytes_);
    }
    thread.request_ = 0;
    if (!feedback.empty()) {
        const auto kind = status == Status::FAILED ? Kind::ERROR : Kind::NOTICE;
        turn.items_.push_back({++sequence_, kind, status, translate_(feedback)});
    }
    Notify(thread);
}

/**
 * @brief Publish a transcript invalidation without transmitting user content.
 * @param thread Originating conversation on the document UI thread.
 */
void Session::Notify(const Thread& thread) const {
    if (const auto events = events_.lock()) {
        events->Publish(ThreadChanged{thread.id_});
    }
}

}
