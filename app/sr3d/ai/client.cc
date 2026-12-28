/**
 * @file client.cc
 * @brief Adapt typed Sr3D turns to two JSON protocols over the shared Net module.
 */

#include "client.h"

#include "common/json/codec.h"
#include "net/protocol/http/client.h"
#include "net/protocol/http/json.h"

#include <algorithm>
#include <chrono>
#include <iterator>

namespace XOS::Sr3d::Detail::Ai {
namespace {

using Common::Value;
using Net::JsonArray;
using Net::JsonObject;
using Key = std::string_view;

/**
 * @brief Constrain model claims to capabilities exposed in the current request.
 */
constexpr Key kInstructions =
    "You are Sr3D's 3D printing assistant. Answer in the user's language. "
    "Use only the tools actually supplied. Never claim an edit or inspection was performed "
    "without a successful tool result. If no tool is available, give instructions.";

/**
 * @brief Resolve an allowlisted operation to its provider name.
 * @param tool Operation from the local allowlist.
 * @return Static name or an empty view when no tool is requested.
 */
Key Name(Tool tool) {
    switch (tool) {
    case Tool::STATS: return "scene_stats";
    case Tool::FRAME: return "frame_all";
    case Tool::RESET: return "reset_camera";
    default:          return {};
    }
}

/**
 * @brief Describe a parameterless scene tool in the selected API dialect.
 * @param tool Operation from the local allowlist.
 * @param description Short description of the permitted operation.
 * @param responses True for Responses, false for Chat Completions.
 * @return Owned JSON tool schema.
 */
Value Definition(Tool tool, Key description, bool responses) {
    /*
     * No argument can identify an arbitrary file, command or object.
     */
    const auto params = JsonObject({
        {                "type",       "object"},
        {          "properties", JsonObject({})},
        {"additionalProperties",          false}
    });
    if (responses) {
        return JsonObject({
            {       "type",  "function"},
            {       "name",  Name(tool)},
            {"description", description},
            { "parameters",      params}
        });
    }
    return JsonObject({
        {    "type",                                        "function"                },
        {"function",
         JsonObject(
         {{"name", Name(tool)}, {"description", description}, {"parameters", params}})}
    });
}

/**
 * @brief Serialize a prompt and its optional original image for this turn.
 * @param item Transcript entry borrowed during composition.
 * @param responses True for Responses, false for Chat Completions.
 * @return Plain text or an owned multimodal content array.
 */
Value UserContent(const Item& item, bool responses) {
    if (!item.image_ || item.image_->bytes_.empty()) {
        return Value(item.text_);
    }

    /*
     * An image-only prompt omits the optional text part.
     */
    Value::Array content;
    if (!item.text_.empty()) {
        content.push_back(JsonObject({
            {"type", responses ? "input_text" : "text"},
            {"text",                        item.text_}
        }));
    }

    /*
     * The two protocols use different shapes for the same inline image.
     */
    auto url = item.image_->DataUrl();
    if (responses) {
        content.push_back(JsonObject({
            {     "type",  "input_image"},
            {"image_url", std::move(url)}
        }));
    } else {
        content.push_back(JsonObject({
            {     "type",                           "image_url"},
            {"image_url", JsonObject({{"url", std::move(url)}})}
        }));
    }
    return Value(std::move(content));
}

/**
 * @brief Append only completed items and preserve function call pairings.
 * @param messages Destination array in chronological order.
 * @param turn User turn including any correlated tool results.
 * @param responses True for Responses, false for Chat Completions.
 */
void Append(Value::Array& messages, const Turn& turn, bool responses) {
    /*
     * A completed image-only turn no longer has a replayable prompt. Avoid an orphaned answer.
     */
    if (turn.items_.empty() ||
        (turn.items_.front().text_.empty() && turn.status_ == Status::COMPLETED)) {
        return;
    }
    for (const auto& item : turn.items_) {
        if (item.status_ != Status::COMPLETED) {
            continue;
        }
        switch (item.kind_) {
        case Kind::USER_MESSAGE:
            if (!item.text_.empty() || (item.image_ && !item.image_->bytes_.empty())) {
                messages.push_back(JsonObject({
                    {"role", "user"},
                    {"content", UserContent(item, responses)}
                }));
            }
            break;
        case Kind::AGENT_MESSAGE:
            messages.push_back(JsonObject({
                {   "role", "assistant"},
                {"content",  item.text_}
            }));
            break;
        case Kind::TOOL_CALL:
            if (responses) {
                messages.push_back(JsonObject({
                    {     "type",  "function_call"},
                    {     "name", Name(item.tool_)},
                    {  "call_id",    item.call_id_},
                    {"arguments",             "{}"}
                }));
            } else {
                const auto function = JsonObject({
                    {     "name", Name(item.tool_)},
                    {"arguments",             "{}"}
                });
                const auto call     = JsonObject({
                    {      "id", item.call_id_},
                    {    "type",    "function"},
                    {"function",      function}
                });
                messages.push_back(JsonObject({
                    {      "role",       "assistant"},
                    {"tool_calls", JsonArray({call})}
                }));
            }
            break;
        case Kind::TOOL_RESULT:
            messages.push_back(
                responses ? JsonObject({
                                {   "type", "function_call_output"},
                                {"call_id",          item.call_id_},
                                { "output",           item.output_}
            })
                          : JsonObject(
                                {{"role", "tool"},
                                 {"tool_call_id", item.call_id_},
                                 {"content", item.output_}}));
            break;
        default: break;
        }
    }
}

/**
 * @brief Read an optional JSON string without converting other types.
 * @param value Source JSON object.
 * @param field Expected property name.
 * @return View into the source value, empty on a missing or invalid field.
 */
Key Text(const Value& value, Key field) {
    /*
     * Borrow only actual strings from the response tree.
     */
    const auto* text = value.FindScalar<std::string>(field);
    return text ? Key(*text) : Key{};
}

/**
 * @brief Read an optional JSON array without copying its entries.
 * @param value Source JSON object.
 * @param field Expected property name.
 * @return Borrowed array or null when absent or of the wrong type.
 */
const Value::Array* List(const Value& value, Key field) {
    /*
     * Treat absent or non-array properties as unavailable.
     */
    const auto* list = value.Find(field);
    return list ? list->GetArray() : nullptr;
}

/**
 * @brief Reject unknown names, repeated calls and unexpected arguments before dispatch.
 * @param call Provider function call to validate.
 * @param responses True for Responses, false for Chat Completions.
 * @param reply Completion to populate with validated text, call metadata or an error key.
 */
void Function(const Value& call, bool responses, Reply& reply) {
    /*
     * Only one function request with a bounded identifier may be dispatched at a time.
     */
    const auto* function = responses ? &call : call.Find("function");
    const auto  id       = Text(call, responses ? "call_id" : "id");
    if (!function || id.empty() || id.size() > 256 || reply.tool_ != Tool::NONE ||
        (!responses && Text(call, "type") != "function")) {
        reply.error_ = "@aiToolError";
        return;
    }

    /*
     * Reject extra fields even if the provider ignored the advertised schema.
     */
    const auto args = Common::ParseJson(Text(*function, "arguments"));
    if (!args || !args.GetValue().GetObject() || !args.GetValue().GetObject()->entries_.empty()) {
        reply.error_ = "@aiToolError";
        return;
    }
    for (auto tool : {Tool::STATS, Tool::FRAME, Tool::RESET}) {
        if (Text(*function, "name") == Name(tool)) {
            reply.tool_    = tool;
            reply.call_id_ = id;
            return;
        }
    }
    reply.error_ = "@aiToolError";
}

/**
 * @brief Collect supported text and refusal parts in their original order.
 * @param message Source response message.
 * @param reply Completion to populate with validated text, call metadata or an error key.
 */
void Content(const Value& message, Reply& reply) {
    if (const auto* parts = List(message, "content")) {
        for (const auto& part : *parts) {
            const auto type = Text(part, "type");
            if (type == "text" || type == "output_text") {
                reply.text_ += Text(part, "text");
            } else if (type == "refusal") {
                reply.text_ += Text(part, "refusal");
            }
        }
    } else {
        reply.text_ += Text(message, "content");
        if (reply.text_.empty()) {
            reply.text_ += Text(message, "refusal");
        }
    }
}

/**
 * @brief Map transport failures without exposing provider bodies or credentials.
 * @param status HTTP response status or zero for transport failure.
 * @return Static localized error key.
 */
Key Failure(long status) {
    if (status == 401 || status == 403) {
        return "@aiDenied";
    }
    if (status == 429) {
        return "@aiLimit";
    }
    return status ? "@aiHttpError" : "@aiNetworkError";
}

}

/**
 * @brief Bind delivery to one document without opening a connection.
 * @param events Document event bus, borrowed weakly for asynchronous delivery.
 */
Client::Client(std::weak_ptr<WindowEvents> events) : events_(std::move(events)) {
}

/**
 * @brief Release the HTTP client after outstanding turns have been stopped.
 */
Client::~Client() = default;

/**
 * @brief Construct bounded context in the configured protocol.
 * @param options Validated endpoint, model and permissions for this request.
 * @param thread Originating conversation on the document UI thread.
 * @return Owned JSON request without credentials or local paths.
 */
Value Client::Encode(const Connection& options, const Thread& thread) {
    /*
     * Responses separates the instruction string from the input array.
     */
    const bool   responses = options.url_.ends_with("/responses");
    Value::Array messages;
    if (!responses) {
        messages.push_back(JsonObject({
            {   "role",      "system"},
            {"content", kInstructions}
        }));
    }

    /*
     * Bound context by both bytes and complete turns. A tool call never loses its matching result.
     */
    std::size_t bytes = 0;
    auto        begin = thread.turns_.end();
    while (begin != thread.turns_.begin() && thread.turns_.end() - begin < 16) {
        const auto& turn = *std::prev(begin);
        if (!turn.generation_ || turn.generation_ != thread.turns_.back().generation_) {
            break;
        }
        for (const auto& item : turn.items_) {
            bytes += item.text_.size() + item.output_.size();
        }
        if (bytes > 96 * 1024 && begin != thread.turns_.end()) {
            break;
        }
        --begin;
    }
    for (auto it = begin; it != thread.turns_.end(); ++it) {
        if (it->status_ == Status::COMPLETED || it->status_ == Status::IN_PROGRESS) {
            Append(messages, *it, responses);
        }
    }

    /*
     * Keep auth in the HTTP layer and disable server-side response storage.
     */
    Value::Object object;
    auto&         fields = object.entries_;
    fields.emplace("model", Value(options.model_));
    fields.emplace(responses ? "input" : "messages", Value(std::move(messages)));
    fields.emplace("store", Value(false));
    if (responses) {
        fields.emplace("instructions", Value(std::string(kInstructions)));
    }
    if (options.tools_) {
        fields.emplace("parallel_tool_calls", Value(false));
        fields.emplace(
            "tools",
            JsonArray(
                {Definition(
                     Tool::STATS, "Read object, selected object and triangle counts.", responses),
                 Definition(Tool::FRAME, "Fit all objects in the current viewport.", responses),
                 Definition(Tool::RESET, "Restore the default camera.", responses)}));
    }
    return Value(std::move(object));
}

/**
 * @brief Decode one non-streaming completion and validate requested actions.
 * @param body Parsed JSON owned by the network completion.
 * @param responses True for Responses, false for Chat Completions.
 * @param reply Completion to populate with validated text, call metadata or an error key.
 */
void Client::Decode(const Value& body, bool responses, Reply& reply) {
    if (responses) {
        if (Text(body, "status") != "completed") {
            reply.error_ = "@aiInvalidReply";
            return;
        }
        if (const auto* output = List(body, "output")) {
            for (const auto& entry : *output) {
                if (Text(entry, "type") == "function_call") {
                    Function(entry, true, reply);
                } else if (Text(entry, "type") == "message") {
                    Content(entry, reply);
                }
            }
        }
    } else if (const auto* choices = List(body, "choices"); choices && !choices->empty()) {
        const auto& choice  = choices->front();
        const auto* message = choice.Find("message");
        if (message && Text(choice, "finish_reason") != "length") {
            Content(*message, reply);
            if (const auto* calls = List(*message, "tool_calls")) {
                for (const auto& call : *calls) {
                    Function(call, false, reply);
                }
            }
        }
    }
    if (reply.error_.empty() &&
        ((Trim(reply.text_).empty() && reply.tool_ == Tool::NONE) || reply.text_.size() > 32768)) {
        reply.error_ = "@aiInvalidReply";
    }
}

/**
 * @brief Queue a cancellable request and return results to the UI sequence.
 * @param options Validated endpoint, model and permissions for this request.
 * @param thread Originating conversation on the document UI thread.
 * @return False if submission failed synchronously.
 */
bool Client::Send(const Connection& options, const Thread& thread) {
    /*
     * Capture identifiers and a cancellation token. No worker retains a mutable session.
     */
    if (!thread.Busy()) {
        return false;
    }
    const Reply envelope{thread.id_, thread.turns_.back().id_, thread.request_};
    const bool  responses = options.url_.ends_with("/responses");
    const auto  deliver   = [weak = events_, stop = thread.stop_.get_token()](Reply reply) {
        if (auto channel = weak.lock(); channel && !stop.stop_requested()) {
            static_cast<void>(channel->TryPost(std::move(reply)));
        }
    };
    try {
        /*
         * Prevent credentials following redirects and bound both time and received bytes.
         */
        if (!http_) {
            Net::ClientOptions config;
            config.follow_redirects_        = false;
            config.timeout_                 = std::chrono::seconds(90);
            config.max_response_body_bytes_ = 1024 * 1024;
            http_                           = std::make_unique<Net::Client>(std::move(config));
        }

        /*
         * Callbacks share the same stop token as the request and never expose the key.
         */
        Net::RequestOptions request;
        request.headers_ = {
            {"Authorization", "Bearer " + options.token_},
            {       "Accept",         "application/json"}
        };
        request.stop_token_ = thread.stop_.get_token();
        Net::RequestCallbacks callbacks;
        callbacks.on_response_ = [envelope, deliver, responses](const Net::Response& response) {
            /*
             * Keep provider errors separate from assistant content and localized feedback.
             */
            auto reply = envelope;
            try {
                if (response.status_ >= 200 && response.status_ < 300) {
                    Decode(response.Json(), responses, reply);
                } else {
                    reply.error_ = Failure(response.status_);
                }
            } catch (...) {
                reply.error_ = "@aiInvalidReply";
            }
            deliver(std::move(reply));
        };
        callbacks.on_error_ = [envelope, deliver](const Net::Error& error) {
            /*
             * Do not forward transport diagnostics containing user-supplied endpoint details.
             */
            auto reply   = envelope;
            reply.error_ = error.Kind() == Net::ErrorKind::TIMEOUT
                               ? "@aiTimeout"
                               : Failure(error.Status().value_or(0));
            deliver(std::move(reply));
        };
        static_cast<void>(http_->PostJsonWithCallbacks(
            options.url_, Encode(options, thread), std::move(callbacks), std::move(request)));
        return true;
    } catch (...) {
        return false;
    }
}

}
